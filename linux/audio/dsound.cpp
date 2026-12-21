// SPDX-License-Identifier: GPL-3.0-or-later
#include "sdl_audio.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <initguid.h>
#include <dsound.h>

namespace
{
using Byte = std::uint8_t;
constexpr DWORD pool_bytes = 64u * 1024 * 1024;
constexpr WAVEFORMATEX default_format{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};

bool valid(const WAVEFORMATEX& fmt)
{
    return fmt.wFormatTag == WAVE_FORMAT_PCM && fmt.cbSize == 0 &&
           (fmt.nChannels == 1 || fmt.nChannels == 2) &&
           (fmt.wBitsPerSample == 8 || fmt.wBitsPerSample == 16) &&
           fmt.nSamplesPerSec >= DSBFREQUENCY_MIN && fmt.nSamplesPerSec <= DSBFREQUENCY_MAX &&
           fmt.nBlockAlign == fmt.nChannels * (fmt.wBitsPerSample / 8) &&
           fmt.nAvgBytesPerSec == fmt.nSamplesPerSec * fmt.nBlockAlign;
}
SDL_AudioSpec spec(const WAVEFORMATEX& fmt)
{
    return {fmt.wBitsPerSample == 8 ? SDL_AUDIO_U8 : SDL_AUDIO_S16LE, fmt.nChannels,
            static_cast<int>(fmt.nSamplesPerSec)};
}
float gain(LONG level)
{
    // DirectSound volume and pan are expressed in hundredths of a decibel.
    return level <= DSBVOLUME_MIN ? 0.f : std::pow(10.f, level / 2000.f);
}

struct Voice {
    WAVEFORMATEX format;
    std::vector<Byte> samples;
    bool playing = false, looping = false;
    DWORD frequency;
    LONG volume = 0, pan = 0;
    float left = 1, right = 1;
    std::uint64_t phase = 0; // 32.32 source frame index, including resampling fraction

    Voice(const WAVEFORMATEX& fmt, DWORD bytes)
        : format(fmt), samples(bytes, fmt.wBitsPerSample == 8 ? 128 : 0), frequency(fmt.nSamplesPerSec)
    {
    }
    DWORD frames() const { return samples.size() / format.nBlockAlign; }
    DWORD cursor() const { return (phase >> 32) * format.nBlockAlign; }
    void update_gain()
    {
        left = gain(volume - std::max<LONG>(0, pan));
        right = gain(volume + std::min<LONG>(0, pan));
    }
    float read(DWORD frame, DWORD channel) const
    {
        const auto* p = samples.data() + frame * format.nBlockAlign;
        if (format.wBitsPerSample == 8) return (int(p[channel]) - 128) / 128.f;
        std::int16_t sample;
        std::memcpy(&sample, p + 2 * channel, sizeof(sample));
        return sample / 32768.f;
    }
    void mix(float* out, int count, DWORD rate)
    {
        if (!playing) return;
        const DWORD length = frames();
        const std::uint64_t end = std::uint64_t(length) << 32;
        const std::uint64_t step = (std::uint64_t(frequency) << 32) / rate;
        for (int i = 0; i < count; ++i) {
            const DWORD frame = phase >> 32;
            const DWORD next = frame + 1 < length ? frame + 1 : (looping ? 0 : frame);
            const float fraction = static_cast<std::uint32_t>(phase) / 4294967296.f;
            auto interpolate = [&](int channel) {
                const float value = read(frame, channel);
                return value + fraction * (read(next, channel) - value);
            };
            const float l = interpolate(0);
            out[2 * i] += left * l;
            out[2 * i + 1] += right * (format.nChannels == 1 ? l : interpolate(1));
            phase += step;
            if (phase >= end) {
                if (looping)
                    phase %= end;
                else {
                    playing = false;
                    phase = 0;
                    break;
                }
            }
        }
    }
};

// SDL holds the stream lock while requesting samples. Use the same lock
// around COM operations changing playback, so the callback never sees a
// partially changed voice list or data being filled by the game.
struct StreamLock {
    SDL_AudioStream* stream;
    explicit StreamLock(SDL_AudioStream* s) : stream(s) { SDL_LockAudioStream(stream); }
    ~StreamLock() { SDL_UnlockAudioStream(stream); }
    StreamLock(const StreamLock&) = delete;
    StreamLock& operator=(const StreamLock&) = delete;
};

struct Mixer {
    SDL_AudioStream* stream = nullptr;
    WAVEFORMATEX format = default_format;
    Voice* primary = nullptr;
    std::vector<Voice*> voices;
    DWORD level = DSSCL_NORMAL, buffer_bytes = 0;
    int quantum = 0;
    bool failed = false, initialized = false;

    bool open()
    {
        initialized = ra2::audio::init_output();
        if (!initialized) return false;
        const auto input = spec(format);
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &input, provide, this);
        return stream && SDL_ResumeAudioStreamDevice(stream);
    }
    ~Mixer()
    {
        if (stream) SDL_DestroyAudioStream(stream);
        if (initialized) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }

    static void SDLCALL provide(void* user, SDL_AudioStream* stream, int bytes, int)
    {
        auto& mixer = *static_cast<Mixer*>(user);
        if (bytes <= 0 || mixer.failed) return;
        const auto& fmt = mixer.format;
        // SDL asks for unconverted input bytes. Mix at the requested primary
        // rate and let SDL convert that PCM stream to the host audio device.
        mixer.quantum = bytes / fmt.nBlockAlign + (bytes % fmt.nBlockAlign != 0);
        constexpr int batch = 512;
        for (int pending = mixer.quantum; pending > 0; pending -= batch) {
            const int count = std::min(pending, batch);
            float merged[batch * 2]{};
            if (!mixer.primary || mixer.primary->playing)
                for (Voice* voice : mixer.voices)
                    voice->mix(merged, count, fmt.nSamplesPerSec);
            std::int16_t pcm[batch * 2];
            for (int i = 0; i < count * fmt.nChannels; ++i) {
                float value = fmt.nChannels == 2 ? merged[i] : (merged[2 * i] + merged[2 * i + 1]) * 0.5f;
                if (fmt.wBitsPerSample == 8)
                    reinterpret_cast<Byte*>(pcm)[i] = std::clamp(int(value * 128) + 128, 0, 255);
                else
                    pcm[i] = std::clamp(int(value * 32768), -32768, 32767);
            }
            if (!SDL_PutAudioStreamData(stream, pcm, count * fmt.nBlockAlign)) {
                mixer.failed = true;
                return;
            }
        }
    }
};

template <class Impl, class Interface, const GUID& type> class ComObject : public Interface
{
    std::atomic<ULONG> refs{1};

  public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** result) noexcept override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (id != type && id != __uuidof(IUnknown)) return E_NOINTERFACE;
        *result = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override
    {
        const ULONG count = --refs;
        if (!count) delete static_cast<Impl*>(this);
        return count;
    }
};

class Buffer final : public ComObject<Buffer, IDirectSoundBuffer, IID_IDirectSoundBuffer>
{
    const std::shared_ptr<Mixer> mixer;
    const DWORD flags;
    Voice voice;
    // Lock hands the game a private copy. The callback can keep playing
    // previously committed data until Unlock, including across a ring wrap.
    std::vector<Byte> editing;
    DWORD offset = 0, first = 0, second = 0;

    bool primary() const { return flags & DSBCAPS_PRIMARYBUFFER; }
    DWORD write_cursor() const
    {
        // Leave one audio callback's worth of room when streaming.
        if (!voice.playing) return voice.cursor();
        auto lead = std::uint64_t(mixer->quantum) * voice.frequency / mixer->format.nSamplesPerSec;
        lead = std::min<std::uint64_t>(lead, voice.frames() - 1);
        return (voice.cursor() + lead * voice.format.nBlockAlign) % voice.samples.size();
    }
    template <class T> HRESULT get_control(DWORD flag, T* out, const T& value)
    {
        if (!out) return DSERR_INVALIDPARAM;
        if (!(flags & flag)) return DSERR_CONTROLUNAVAIL;
        StreamLock lock(mixer->stream);
        *out = value;
        return DS_OK;
    }

  public:
    Buffer(const std::shared_ptr<Mixer>& owner, const DSBUFFERDESC& request, const WAVEFORMATEX& format)
        : mixer(owner), flags(request.dwFlags | DSBCAPS_LOCSOFTWARE),
          voice(format, request.dwBufferBytes), editing(request.dwBufferBytes)
    {
        if (primary())
            mixer->primary = &voice;
        else
            mixer->voices.push_back(&voice);
        mixer->buffer_bytes += voice.samples.size();
    }
    ~Buffer()
    {
        StreamLock lock(mixer->stream);
        if (primary())
            mixer->primary = nullptr;
        else {
            auto& list = mixer->voices;
            list.erase(std::find(list.begin(), list.end(), &voice));
        }
        mixer->buffer_bytes -= voice.samples.size();
    }
    HRESULT STDMETHODCALLTYPE GetCaps(DSBCAPS* caps) noexcept override
    {
        if (!caps || caps->dwSize != sizeof(*caps)) return DSERR_INVALIDPARAM;
        *caps = {};
        caps->dwSize = sizeof(*caps);
        caps->dwFlags = flags;
        caps->dwBufferBytes = voice.samples.size();
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentPosition(DWORD* play, DWORD* write) noexcept override
    {
        if (primary()) return DSERR_UNSUPPORTED;
        if (!play && !write) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        if (mixer->failed) return DSERR_GENERIC;
        if (play) *play = voice.cursor();
        if (write) *write = write_cursor();
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCurrentPosition(DWORD position) noexcept override
    {
        if (primary()) return DSERR_INVALIDCALL;
        if (position >= voice.samples.size() || position % voice.format.nBlockAlign)
            return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        voice.phase = std::uint64_t(position / voice.format.nBlockAlign) << 32;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFormat(WAVEFORMATEX* out, DWORD length, DWORD* written) noexcept override
    {
        if ((!out && !written) || (out && length < sizeof(*out))) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        if (written) *written = sizeof(*out);
        if (out) *out = voice.format;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFormat(const WAVEFORMATEX* fmt) noexcept override
    {
        if (!primary()) return DSERR_INVALIDCALL;
        if (!fmt) return DSERR_INVALIDPARAM;
        if (!valid(*fmt)) return DSERR_BADFORMAT;
        StreamLock lock(mixer->stream);
        if (mixer->level != DSSCL_PRIORITY) return DSERR_PRIOLEVELNEEDED;
        const auto input = spec(*fmt);
        if (!SDL_SetAudioStreamFormat(mixer->stream, &input, nullptr)) return DSERR_BADFORMAT;
        mixer->format = voice.format = *fmt;
        mixer->quantum = 0;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE GetVolume(LONG* out) noexcept override
    {
        return get_control(DSBCAPS_CTRLVOLUME, out, voice.volume);
    }
    HRESULT STDMETHODCALLTYPE GetPan(LONG* out) noexcept override
    {
        return get_control(DSBCAPS_CTRLPAN, out, voice.pan);
    }
    HRESULT STDMETHODCALLTYPE GetFrequency(DWORD* out) noexcept override
    {
        return get_control(DSBCAPS_CTRLFREQUENCY, out, voice.frequency);
    }
    HRESULT STDMETHODCALLTYPE SetVolume(LONG value) noexcept override
    {
        if (!(flags & DSBCAPS_CTRLVOLUME)) return DSERR_CONTROLUNAVAIL;
        if (value < DSBVOLUME_MIN || value > DSBVOLUME_MAX) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        voice.volume = value;
        voice.update_gain();
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE SetPan(LONG value) noexcept override
    {
        if (!(flags & DSBCAPS_CTRLPAN)) return DSERR_CONTROLUNAVAIL;
        if (value < DSBPAN_LEFT || value > DSBPAN_RIGHT) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        voice.pan = value;
        voice.update_gain();
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFrequency(DWORD value) noexcept override
    {
        if (!(flags & DSBCAPS_CTRLFREQUENCY)) return DSERR_CONTROLUNAVAIL;
        if (value == DSBFREQUENCY_ORIGINAL) value = voice.format.nSamplesPerSec;
        if (value < DSBFREQUENCY_MIN || value > DSBFREQUENCY_MAX) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        voice.frequency = value;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStatus(DWORD* out) noexcept override
    {
        if (!out) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        *out = voice.playing ? DSBSTATUS_PLAYING | (voice.looping ? DSBSTATUS_LOOPING : 0) : 0;
        return mixer->failed ? DSERR_GENERIC : DS_OK;
    }
    HRESULT STDMETHODCALLTYPE Play(DWORD reserved, DWORD priority, DWORD options) noexcept override
    {
        if (reserved || priority) return DSERR_INVALIDPARAM;
        if (options & ~(DSBPLAY_LOOPING | DSBPLAY_LOCSOFTWARE)) return DSERR_UNSUPPORTED;
        if (primary() && !(options & DSBPLAY_LOOPING)) return DSERR_INVALIDPARAM;
        StreamLock lock(mixer->stream);
        if (mixer->failed) return DSERR_GENERIC;
        voice.playing = true;
        voice.looping = options & DSBPLAY_LOOPING;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE Stop() noexcept override
    {
        StreamLock lock(mixer->stream);
        voice.playing = false;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE Lock(DWORD start, DWORD bytes, void** ptr1, DWORD* len1, void** ptr2,
                                   DWORD* len2, DWORD options) noexcept override
    {
        if (primary()) return DSERR_INVALIDCALL;
        if (!ptr1 || !len1 || bool(ptr2) != bool(len2)) return DSERR_INVALIDPARAM;
        if (options & ~(DSBLOCK_FROMWRITECURSOR | DSBLOCK_ENTIREBUFFER)) return DSERR_UNSUPPORTED;
        StreamLock lock(mixer->stream);
        if (first) return DSERR_INVALIDCALL;
        const DWORD capacity = voice.samples.size();
        if (options & DSBLOCK_FROMWRITECURSOR) start = write_cursor();
        if (options & DSBLOCK_ENTIREBUFFER) bytes = capacity;
        if (start >= capacity || !bytes || bytes > capacity) return DSERR_INVALIDPARAM;
        offset = start;
        first = std::min(bytes, capacity - offset);
        second = ptr2 ? bytes - first : 0;
        auto* data = voice.samples.data();
        std::memcpy(editing.data() + offset, data + offset, first);
        *ptr1 = editing.data() + offset;
        *len1 = first;
        if (ptr2) {
            if (second) std::memcpy(editing.data(), data, second);
            *ptr2 = second ? editing.data() : nullptr;
            *len2 = second;
        }
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE Unlock(void* p1, DWORD n1, void* p2, DWORD n2) noexcept override
    {
        StreamLock lock(mixer->stream);
        if (!first) return DSERR_INVALIDCALL;
        if (p1 != editing.data() + offset || n1 > first || p2 != (second ? editing.data() : nullptr) ||
            n2 > second)
            return DSERR_INVALIDPARAM;
        std::memcpy(voice.samples.data() + offset, p1, n1);
        if (n2) std::memcpy(voice.samples.data(), p2, n2);
        first = second = 0;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE Restore() noexcept override
    {
        // Software buffers never lose their contents to another application.
        StreamLock lock(mixer->stream);
        return mixer->failed ? DSERR_GENERIC : DS_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(IDirectSound*, const DSBUFFERDESC*) noexcept override
    {
        return DSERR_ALREADYINITIALIZED;
    }
};

class Device final : public ComObject<Device, IDirectSound, IID_IDirectSound>
{
    std::shared_ptr<Mixer> mixer = std::make_shared<Mixer>();

  public:
    bool open() { return mixer->open(); }
#ifdef RA2_TEST_AUDIO
    SDL_AudioDeviceID id() const { return SDL_GetAudioStreamDevice(mixer->stream); }
#endif
    HRESULT STDMETHODCALLTYPE CreateSoundBuffer(const DSBUFFERDESC* request, IDirectSoundBuffer** result,
                                                IUnknown* outer) noexcept override
    {
        if (!result) return DSERR_INVALIDPARAM;
        *result = nullptr;
        if (outer) return DSERR_NOAGGREGATION;
        if (!request ||
            (request->dwSize != sizeof(*request) && request->dwSize != sizeof(DSBUFFERDESC1)) ||
            request->dwReserved)
            return DSERR_INVALIDPARAM;
        const DWORD flags = request->dwFlags, bytes = request->dwBufferBytes;
        const bool primary = flags & DSBCAPS_PRIMARYBUFFER;
        StreamLock lock(mixer->stream);
        if (mixer->failed) return DSERR_GENERIC;
        if (primary) {
            if (flags != DSBCAPS_PRIMARYBUFFER) return DSERR_UNSUPPORTED;
            if (bytes || request->lpwfxFormat) return DSERR_INVALIDPARAM;
            if (mixer->primary) return DSERR_ALLOCATED;
        } else {
            if (flags & ~(DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_CTRLFREQUENCY | DSBCAPS_STATIC |
                          DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_LOCSOFTWARE))
                return DSERR_UNSUPPORTED;
            if (!request->lpwfxFormat || !valid(*request->lpwfxFormat)) return DSERR_BADFORMAT;
            if (bytes < DSBSIZE_MIN || bytes > DSBSIZE_MAX || bytes % request->lpwfxFormat->nBlockAlign)
                return DSERR_INVALIDPARAM;
            if (bytes > pool_bytes - mixer->buffer_bytes || mixer->voices.size() >= 256)
                return DSERR_OUTOFMEMORY;
        }
        try {
            *result = new Buffer(mixer, *request, primary ? mixer->format : *request->lpwfxFormat);
            return DS_OK;
        } catch (const std::bad_alloc&) {
            return DSERR_OUTOFMEMORY;
        }
    }
    HRESULT STDMETHODCALLTYPE GetCaps(DSCAPS* caps) noexcept override
    {
        if (!caps || caps->dwSize != sizeof(*caps)) return DSERR_INVALIDPARAM;
        *caps = {};
        caps->dwSize = sizeof(*caps);
        caps->dwFlags = DSCAPS_EMULDRIVER | DSCAPS_CONTINUOUSRATE | DSCAPS_PRIMARYMONO |
                        DSCAPS_PRIMARYSTEREO | DSCAPS_PRIMARY8BIT | DSCAPS_PRIMARY16BIT |
                        DSCAPS_SECONDARYMONO | DSCAPS_SECONDARYSTEREO | DSCAPS_SECONDARY8BIT |
                        DSCAPS_SECONDARY16BIT;
        caps->dwMinSecondarySampleRate = DSBFREQUENCY_MIN;
        caps->dwMaxSecondarySampleRate = DSBFREQUENCY_MAX;
        caps->dwPrimaryBuffers = 1;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND window, DWORD level) noexcept override
    {
        if (!window) return DSERR_INVALIDPARAM;
        if (level != DSSCL_NORMAL && level != DSSCL_PRIORITY) return DSERR_UNSUPPORTED;
        StreamLock lock(mixer->stream);
        mixer->level = level;
        return DS_OK;
    }
    HRESULT STDMETHODCALLTYPE DuplicateSoundBuffer(IDirectSoundBuffer*,
                                                   IDirectSoundBuffer** out) noexcept override
    {
        if (out) *out = nullptr;
        return DSERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE Compact() noexcept override { return DSERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetSpeakerConfig(DWORD*) noexcept override { return DSERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE SetSpeakerConfig(DWORD) noexcept override { return DSERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE Initialize(const GUID*) noexcept override
    {
        return DSERR_ALREADYINITIALIZED;
    }
};
} // namespace

extern "C" HRESULT WINAPI DirectSoundCreate(const GUID* id, IDirectSound** result, IUnknown* outer)
{
    if (!result) return DSERR_INVALIDPARAM;
    *result = nullptr;
    if (outer) return DSERR_NOAGGREGATION;
    if (id && *id != DSDEVID_DefaultPlayback) return DSERR_NODRIVER;
    try {
        auto sound = std::make_unique<Device>();
        if (!sound->open()) return DSERR_NODRIVER;
        *result = sound.release();
        return DS_OK;
    } catch (const std::bad_alloc&) {
        return DSERR_OUTOFMEMORY;
    }
}

#ifdef RA2_TEST_AUDIO
// Expose the logical SDL device only to the test's postmix observer.
SDL_AudioDeviceID ra2_test_audio_id(IDirectSound* sound) { return static_cast<Device*>(sound)->id(); }
#endif
