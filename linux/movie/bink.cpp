// SPDX-License-Identifier: GPL-3.0-or-later
#include "../audio/sdl_audio.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include "always.h"
#include "movies.h"
#include "wwfile.h"
#include "bink.h"
#include "movie_fit.h"
#include "decoder.h"
#include "file_path.h"
#include "handles.h"

namespace {
thread_local char error[256]{};
std::atomic<bool> sound_enabled{false};

BinkInfo* fail(const char* reason)
{
    std::snprintf(error, sizeof(error), "%s", reason);
    return nullptr;
}

struct Movie : BinkInfo {
    int fd = -1;
    int64_t begin = 0, size = 0;
    bool has_audio = false, paused = false, ready = false, initialized_audio = false;
    bool started = false;
    unsigned start_frame = 0;
    int display_width = 0, display_height = 0;
    Uint64 start_time = 0, pause_time = 0;
    std::vector<uint16_t> pixels;
    ra2::movie::Decoder video, audio;
    SDL_AudioStream* stream = nullptr;

    Movie() : BinkInfo{} {}
    ~Movie()
    {
        if (fd >= 0) ::close(fd);
        if (stream) SDL_DestroyAudioStream(stream);
        if (initialized_audio) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    bool open_file(const void* name, unsigned flags)
    {
        if (!name) return false;
        if (flags == 0x800000) {
            auto file = ra2::platform::lookup<ra2::platform::FileHandle>(const_cast<void*>(name));
            if (!file) return false;
            fd = fcntl(file->descriptor(), F_DUPFD_CLOEXEC, 4);
        } else if (!flags) {
            auto file = ra2::files::open_file(static_cast<const char*>(name), FileClass::READ);
            if (file < 0) return false;
            fd = fcntl(file, F_DUPFD_CLOEXEC, 4);
            ::close(file);
        }
        if (fd < 0) return false;
        begin = lseek(fd, 0, SEEK_CUR);
        return begin >= 0;
    }

    bool read_header(int limit)
    {
        struct stat st;
        if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < begin ||
            st.st_size - begin < 44 || (limit >= 0 && limit < 44))
            return false;
        // All supported BIK headers use the same leading little-endian fields.
        uint32_t h[11];
        if (pread(fd, h, sizeof(h), begin) != sizeof(h) || std::memcmp(h, "BIK", 3)) return false;
        size = int64_t(h[1]) + 8;
        Frames = h[2];
        Width = int(h[5]);
        Height = int(h[6]);
        FrameRate = h[7];
        FrameRateDiv = h[8];
        has_audio = h[10] != 0;
        return Frames && Frames <= 1000000 && h[10] <= 32 && size <= st.st_size-begin &&
            (limit < 0 || size <= limit) &&
            size >= 44 + 12*h[10] + 4*Frames && h[3] <= size && Width > 0 && Width <= 4096 &&
            Height > 0 && Height <= 2160 && FrameRateDiv && FrameRateDiv <= FrameRate &&
            FrameRate <= uint64_t(FrameRateDiv)*240 && FrameRateDiv <= 1000000;
    }

    bool due(unsigned frame, Uint64 extra = 0) const
    {
        const auto delay = Uint64((frame - start_frame) * (1.e9 * FrameRateDiv / FrameRate));
        return SDL_GetTicksNS() - start_time >= delay + extra;
    }

    void enqueue_audio(int timeout_ms = 0)
    {
        if (!stream) return;
        // Feed at most a quarter of a second, with no wait on the video thread.
        std::array<unsigned char, 8192> buf;
        while (audio.running()) {
            const int queued = SDL_GetAudioStreamQueued(stream);
            if (queued < 0 || queued >= 44100) break;
            const int n = audio.read_samples(buf.data(), buf.size(), timeout_ms);
            if (!n) {
                if (timeout_ms) audio.close(); // A missing track must not start late.
                if (!audio.running()) SDL_FlushAudioStream(stream);
                break;
            }
            timeout_ms = 0;
            if (!SDL_PutAudioStreamData(stream, buf.data(), n)) break;
        }
    }

    bool seek(unsigned frame)
    {
        const double time = double(frame) * FrameRateDiv / FrameRate;
        ready = started = false;
        if (stream) {
            SDL_PauseAudioStreamDevice(stream);
            SDL_ClearAudioStream(stream);
        }
        if (!video.start(fd, begin, size, false, time)) {
            fail(errno == ENOENT || errno == EACCES ?
                 "Cannot start FFmpeg for Bink video. Set RA2_FFMPEG to the absolute path of ffmpeg." :
                 "Cannot start FFmpeg for Bink video");
            return false;
        }
        // Decode both tracks in parallel. Only this initial read may wait for
        // the audio process. During playback the video loop never waits on it.
        const bool sound = stream && audio.start(fd, begin, size, true, time);
        if (!video.read_frame(pixels.data(), pixels.size()*2)) {
            fail("FFmpeg could not decode a complete Bink frame");
            return false;
        }
        if (sound) enqueue_audio(2000);
        LastFrameNum = FrameNum = start_frame = frame;
        ready = true;
        return true;
    }
};
} // namespace

#ifdef RA2_MOVIE_TEST
SDL_AudioStream* ra2_test_movie_stream(BinkInfo* info) { return static_cast<Movie*>(info)->stream; }
#endif

char* WINAPI BinkGetError() { return error; }
bool ra2::movie::enable_sound(bool enable) { return sound_enabled.exchange(enable); }

void ra2::movie::set_display_size(BinkInfo* info, int width, int height)
{
    auto* movie = static_cast<Movie*>(info);
    if (!movie || width < 1 || height < 1 || width > movie->Width || height > movie->Height) return;
    movie->display_width = width;
    movie->display_height = height;
}

static BinkInfo* open_bink(const void* name, unsigned flags, int limit) try
{
    error[0] = 0;
    auto m = std::make_unique<Movie>();
    if (!m->open_file(name, flags)) return fail("Cannot open Bink file");
    if (!m->read_header(limit)) return fail("Invalid or unsupported Bink header");
    m->pixels.resize(m->Width * m->Height);
    if (sound_enabled && m->has_audio && ra2::audio::init_output()) {
        m->initialized_audio = true;
        const SDL_AudioSpec format{SDL_AUDIO_S16LE, 2, 44100};
        m->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, nullptr, nullptr);
    }
    if (!m->seek(0)) return nullptr;
    return m.release();
} catch (const std::bad_alloc&) {
    return fail("Out of memory while opening Bink file");
}

BinkInfo* WINAPI BinkOpen(const void* name, unsigned flags)
{
    return open_bink(name, flags, -1);
}

BinkInfo* ra2::movie::open_bink_member(void* handle, int length)
{
    return open_bink(handle, 0x800000, std::max(0, length));
}

void WINAPI BinkClose(BinkInfo* info) { delete static_cast<Movie*>(info); }

void* WINAPI BinkOpenDirectSound(UINT_PTR handle) { return reinterpret_cast<void*>(handle); }
int WINAPI BinkSetSoundSystem(void* callback, UINT_PTR handle)
{
    sound_enabled = callback && handle;
    return sound_enabled ? 1 : 0;
}

int WINAPI BinkSetVolume(BinkInfo* info, int value)
{
    auto m = static_cast<Movie*>(info);
    return m && m->stream && SDL_SetAudioStreamGain(m->stream, std::clamp(value, 0, 32768) / 32768.f);
}

int WINAPI BinkPause(BinkInfo* info, int pause)
{
    auto m = static_cast<Movie*>(info);
    if (!m || m->paused == bool(pause)) return m && m->paused;
    m->paused = pause;
    if (!m->started) return m->paused;
    if (pause) {
        m->pause_time = SDL_GetTicksNS();
        if (m->stream) SDL_PauseAudioStreamDevice(m->stream);
    } else {
        m->start_time += SDL_GetTicksNS() - m->pause_time;
        if (m->stream) SDL_ResumeAudioStreamDevice(m->stream);
    }
    return m->paused;
}

int WINAPI BinkWait(BinkInfo* info)
{
    auto m = static_cast<Movie*>(info);
    if (!m || m->paused || m->FrameNum >= m->Frames) return 1;
    m->enqueue_audio();
    return m->started && !m->due(m->FrameNum);
}

int WINAPI BinkAtEnd(BinkInfo* info)
{
    auto m = static_cast<Movie*>(info);
    if (!m) return 1;
    if (m->FrameNum < m->Frames) return 0;
    // BinkNextFrame advances the counter when a frame is displayed. Keep
    // the last frame and its audio for the rest of that frame interval.
    if (!m->started) return 1;
    if (m->paused) return 0;
    m->enqueue_audio();
    if (!m->due(m->Frames)) return 0;
    // SDL may still have the final partial device buffer. Bound the wait
    // when the file has a longer soundtrack or the device stops responding.
    return !m->stream || SDL_GetAudioStreamQueued(m->stream) <= 0 || m->due(m->Frames, 80000000);
}

int WINAPI BinkDoFrame(BinkInfo* info)
{
    auto m = static_cast<Movie*>(info);
    if (!m || m->FrameNum >= m->Frames) return -1;
    if (!m->ready && !m->video.read_frame(m->pixels.data(), m->pixels.size() * 2)) {
        m->FrameNum = m->Frames;
        m->started = false;
        fail("Truncated Bink video");
        return -1;
    }
    m->ready = true;
    m->enqueue_audio();
    if (!m->started) {
        // Opening a movie can also load fonts and subtitles. Start its clock
        // only when the caller actually presents the first frame.
        m->started = true;
        m->start_time = m->pause_time = SDL_GetTicksNS();
        if (m->stream && !m->paused) SDL_ResumeAudioStreamDevice(m->stream);
    }
    return 0;
}

void WINAPI BinkNextFrame(BinkInfo* info)
{
    auto m = static_cast<Movie*>(info);
    if (m && m->FrameNum < m->Frames) {
        m->ready = false;
        m->LastFrameNum = m->FrameNum++;
    }
}

void WINAPI BinkGoto(BinkInfo* info, unsigned frame, int)
{
    auto m = static_cast<Movie*>(info);
    if (m && !m->seek(std::min(frame, m->Frames-1))) m->FrameNum = m->Frames;
}

// The native DirectDraw implementation exposes only RGB565 for movies.
int WINAPI BinkDDSurfaceType(void* surface) { return surface ? 0 : -1; }

int WINAPI BinkCopyToBuffer(BinkInfo* info, void* buffer, int pitch, unsigned height,
                            unsigned x, unsigned y, unsigned)
{
    auto m = static_cast<Movie*>(info);
    if (!m || !buffer || pitch <= 0 || x >= unsigned(pitch/2) || y >= height ||
        height > SIZE_MAX/unsigned(pitch)) return -1;
    const int w = m->display_width ? m->display_width : m->Width;
    const int h = m->display_height ? m->display_height : m->Height;
    const int cropped_width = int(std::min(unsigned(w), unsigned(pitch/2)-x));
    const int cropped_height = int(std::min(unsigned(h), height-y));
    ra2::movie::copy_frame(static_cast<uint8_t*>(buffer) + y*pitch + 2*x, pitch, w, h,
                           m->pixels.data(), m->Width*2, m->Width, m->Height,
                           {0, 0, cropped_width, cropped_height});
    return 0;
}
