// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <array>
#include <memory>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include "always.h"
#include "movies.h"
#include "movie_fit.h"
#include "bink.h"
#include "decoder.h"
#include "game_directory.h"

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "movie check at line %d: %s (%s)\n", __LINE__, #expr, BinkGetError()); \
    return 1; } } while (0)

SDL_AudioStream* ra2_test_movie_stream(BinkInfo*);

namespace {
struct Levels {
    std::atomic<int> positive{0}, negative{0};
};

void SDLCALL observe(void* data, const SDL_AudioSpec* spec, float* samples, int bytes)
{
    if (spec->format != SDL_AUDIO_F32 || spec->channels != 2 || bytes < 8) return;
    auto& levels = *static_cast<Levels*>(data);
    const int sample = std::lround(samples[0] * 32768.f);
    if (sample > 1000) levels.positive = sample;
    if (sample < -1000) levels.negative = sample;
}

int check_sync()
{
    Levels out;
    auto* movie = BinkOpen("sync.bik", 0);
    CHECK(movie && movie->Frames == 24);
    auto* stream = ra2_test_movie_stream(movie);
    CHECK(stream && SDL_GetAudioStreamQueued(stream) > 0);
    const auto device = SDL_GetAudioStreamDevice(stream);
    CHECK(device && SDL_AudioDevicePaused(device));
    CHECK(SDL_SetAudioPostmixCallback(device, observe, &out));
    CHECK(BinkSetVolume(movie, 16384));
    // Simulate loading a font and subtitles before the first frame.
    SDL_Delay(70);
    CHECK(SDL_AudioDevicePaused(device) && !out.positive && !out.negative);
    const auto begin = SDL_GetTicksNS();
    Uint64 paused = 0;
    std::array<uint16_t, 16 * 16> pixels{};
    uint16_t dark = 0, light = 0;
    while (!BinkAtEnd(movie)) {
        CHECK(SDL_GetTicksNS() - begin < 5000000000ULL);
        if (BinkWait(movie)) {
            SDL_Delay(2);
            continue;
        }
        CHECK(BinkDoFrame(movie) == 0);
        CHECK(BinkCopyToBuffer(movie, pixels.data(), 32, 16, 0, 0, 0) == 0);
        if (movie->FrameNum == 0) dark = pixels[0];
        if (movie->FrameNum == 8) light = pixels[0];
        BinkNextFrame(movie);
        if (movie->FrameNum == 6) {
            const auto start = SDL_GetTicksNS();
            CHECK(BinkPause(movie, 1) && SDL_AudioDevicePaused(device));
            SDL_Delay(80);
            CHECK(BinkWait(movie) && !BinkAtEnd(movie));
            paused = SDL_GetTicksNS() - start;
            CHECK(!BinkPause(movie, 0));
        }
    }
    const auto elapsed = SDL_GetTicksNS() - begin;
    const auto duration = 1000000000ULL * movie->Frames * movie->FrameRateDiv / movie->FrameRate;
    CHECK(elapsed >= duration + paused);
    CHECK(dark < light && out.positive > 1000 && out.positive < 4800 && out.negative < -1000);

    // The first 64 samples in frame 8 overlap the previous DCT block.
    // Seek one frame further in. The previous positive block must not
    // be heard again after the seek, even when it happens while paused.
    CHECK(BinkPause(movie, 1));
    BinkGoto(movie, 9, 0);
    CHECK(movie->FrameNum == 9 && BinkWait(movie) && SDL_AudioDevicePaused(device));
    CHECK(SDL_GetAudioStreamQueued(stream) > 0);
    out.positive = out.negative = 0;
    CHECK(!BinkPause(movie, 0) && !BinkWait(movie) && !BinkDoFrame(movie));
    CHECK(BinkCopyToBuffer(movie, pixels.data(), 32, 16, 0, 0, 0) == 0 && pixels[0] == light);
    const auto limit = SDL_GetTicks() + 1500;
    while (!out.negative && SDL_GetTicks() < limit) SDL_Delay(2);
    CHECK(out.negative < -1000 && !out.positive);
    CHECK(SDL_SetAudioPostmixCallback(device, nullptr, nullptr));
    BinkClose(movie);
    std::puts("Bink audio and video start, pause, final frame and seek OK");
    return 0;
}
} // namespace

int main()
{
    // The fitted image occupies only part of the source. Check the
    // last column, row stride, a clipped position and unaligned output.
    constexpr uint16_t src[] = {1,2,3,4,99, 5,6,7,8,99, 9,10,11,12,99, 13,14,15,16,99};
    std::array<unsigned char, 15> box{};
    ra2::movie::copy_frame(box.data()+1, 7, 2, 2, src, 10, 4, 4, {0,0,2,2});
    CHECK((box == std::array<unsigned char,15>{0,6,0,8,0,0,0,0,14,0,16,0,0,0,0}));
    box.fill(0);
    ra2::movie::copy_frame(box.data(), 7, 3, 3, src, 10, 4, 4, {1,1,2,2});
    CHECK((box == std::array<unsigned char,15>{11,0,12,0,0,0,0,15,0,16,0,0,0,0,0}));
    CHECK(ra2::platform::set_game_directory("."));
    CHECK(!BinkOpen("absent.bik", 0) && *BinkGetError());
    CHECK(!BinkOpen("invalid.bik", 0) && *BinkGetError());
    CHECK(!BinkOpen("broken.bik", 0) && *BinkGetError());
    const auto file = CreateFileA("archive.mix", GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);
    // One MIX entry, with a four-byte flags word and 18 bytes of directory.
    CHECK(SetFilePointer(file, 22, nullptr, FILE_BEGIN) == 22);
    BinkInfo* movie = BinkOpen(file, 0x800000);
    CHECK(movie);
    CHECK(CloseHandle(file));
    CHECK(movie->Width == 16 && movie->Height == 16 && movie->Frames == 6);
    CHECK(BinkPause(movie, 1) == 1 && BinkWait(movie));
    CHECK(BinkPause(movie, 0) == 0);
    std::array<uint16_t, 18 * 18> pixels{};
    std::array<uint16_t, 6> levels{};
    for (unsigned i=0; i<6; ++i) {
        CHECK(movie->FrameNum == i);
        CHECK(BinkDoFrame(movie) == 0);
        CHECK(BinkCopyToBuffer(movie, pixels.data(), 36, 18, 1, 1, 0) == 0);
        CHECK(pixels[0] == 0 && pixels.back() == 0);
        levels[i] = pixels[19];
        BinkNextFrame(movie);
    }
    CHECK(movie->FrameNum == 6 && BinkWait(movie));
    CHECK(levels[0] < levels[1] && levels[1] < levels[2] && levels[5] == levels[0]);
    BinkGoto(movie, 2, 0);
    CHECK(movie->FrameNum == 2 && BinkDoFrame(movie) == 0);
    CHECK(BinkCopyToBuffer(movie, pixels.data(), 36, 18, 17, 17, 0) == 0);
    CHECK(pixels.back() == levels[2]);
    CHECK(BinkCopyToBuffer(movie, pixels.data(), 36, 18, 18, 18, 0) < 0);
    BinkClose(movie);

    for (auto* name : {"wide.bik", "tall.bik"}) {
        movie = BinkOpen(name, 0);
        CHECK(movie && BinkDoFrame(movie) == 0);
        const bool wide = movie->Width == 864;
        const int width = wide ? 800 : 300, height = wide ? 400 : 600;
        ra2::movie::set_display_size(movie, width, height);
        auto image = std::make_unique<uint16_t[]>(800*600);
        CHECK(!BinkCopyToBuffer(movie, image.get(), 1600, 600, wide ? 0 : 250, wide ? 100 : 0, 0));
        for (int y = 0; y < 600; ++y) {
            for (int x = 0; x < 800; ++x) {
                bool inside = wide ? (y >= 100 && y < 500) : (x >= 250 && x < 550);
                CHECK((image[y*800+x] != 0) == inside);
            }
        }
        BinkClose(movie);
    }

    CHECK(!ra2::movie::enable_sound(true));
    movie = BinkOpen("silent.bik", 0);
    CHECK(movie && BinkSetVolume(movie, 16384));
    CHECK(BinkPause(movie, 1) && !BinkPause(movie, 0));
    BinkClose(movie);
    CHECK(!check_sync());
    CHECK(ra2::movie::enable_sound(false));

    // Verify FFmpeg supplied the expected 44.1 kHz stereo samples, even if
    // the SDL dummy device consumed its entire queue before we could inspect it.
    const int fd = open("silent.bik", O_RDONLY | O_CLOEXEC);
    CHECK(fd >= 0);
    const int input = fcntl(fd, F_DUPFD_CLOEXEC, 4);
    CHECK(input >= 0 && close(fd) == 0);
    ra2::movie::Decoder audio;
    CHECK(audio.start(input, 0, lseek(input, 0, SEEK_END), true, 0));
    CHECK(close(input) == 0);
    std::array<unsigned char, 6 * 960 * 2 * 2 * 2> samples;
    samples.fill(0xff);
    CHECK(audio.read_frame(samples.data(), samples.size()));
    for (auto sample : samples) CHECK(sample == 0);
    return 0;
}
