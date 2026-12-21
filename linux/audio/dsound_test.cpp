// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <dsound.h>

SDL_AudioDeviceID ra2_test_audio_id(IDirectSound*);

#define CHECK(expr)                                                                                      \
    do {                                                                                                 \
        if (!(expr)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: %s (SDL: %s)\n", __FILE__, __LINE__, #expr, SDL_GetError());    \
            std::abort();                                                                                \
        }                                                                                                \
    } while (false)

namespace
{
struct Capture {
    std::atomic<int> left{0}, right{0}, calls{0};
};

// Observe actual SDL output, after conversion, pan, volume and summing.
void SDLCALL record(void* user, const SDL_AudioSpec* spec, float* data, int bytes)
{
    auto& c = *static_cast<Capture*>(user);
    if (spec->channels != 2 || spec->format != SDL_AUDIO_F32 || bytes < 8) return;
    const int frames = bytes / 8;
    float left = 0, right = 0;
    for (int i = 0; i < frames; i++) {
        left += data[i * 2];
        right += data[i * 2 + 1];
    }
    c.left = std::lround(1000 * left / frames);
    c.right = std::lround(1000 * right / frames);
    ++c.calls;
}

void expect(const Capture& c, int left, int right)
{
    const int start = c.calls;
    const auto end = SDL_GetTicks() + 2000;
    while (SDL_GetTicks() < end) {
        if (c.calls >= start + 2 && std::abs(c.left - left) <= 5 && std::abs(c.right - right) <= 5)
            return;
        SDL_Delay(2);
    }
    std::fprintf(stderr, "expected %d,%d observed %d,%d after %d SDL callbacks\n", left, right,
                 c.left.load(), c.right.load(), c.calls - start);
    std::abort();
}

IDirectSoundBuffer* primary(IDirectSound* sound)
{
    DSBUFFERDESC desc{};
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DSBCAPS_PRIMARYBUFFER;
    IDirectSoundBuffer *p = nullptr, *other = nullptr;
    CHECK(sound->CreateSoundBuffer(&desc, &p, nullptr) == DS_OK && p);
    CHECK(sound->CreateSoundBuffer(&desc, &other, nullptr) == DSERR_ALLOCATED && !other);
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
    CHECK(p->SetFormat(&format) == DSERR_PRIOLEVELNEEDED);
    CHECK(sound->SetCooperativeLevel(reinterpret_cast<HWND>(sound), DSSCL_PRIORITY) == DS_OK);
    CHECK(p->SetFormat(&format) == DS_OK);
    CHECK(p->SetVolume(-100) == DSERR_CONTROLUNAVAIL);
    CHECK(p->Play(0, 0, 0) == DSERR_INVALIDPARAM);
    CHECK(p->Play(0, 0, DSBPLAY_LOOPING) == DS_OK);
    return p;
}

IDirectSoundBuffer* channel(IDirectSound* sound, WAVEFORMATEX format, DWORD bytes, DWORD flags)
{
    DSBUFFERDESC desc{};
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_CTRLFREQUENCY | flags;
    desc.dwBufferBytes = bytes;
    desc.lpwfxFormat = &format;
    IDirectSoundBuffer* b = nullptr;
    format.wFormatTag = WAVE_FORMAT_ADPCM;
    CHECK(sound->CreateSoundBuffer(&desc, &b, nullptr) == DSERR_BADFORMAT && !b);
    format.wFormatTag = WAVE_FORMAT_PCM;
    desc.dwFlags |= DSBCAPS_CTRL3D;
    CHECK(sound->CreateSoundBuffer(&desc, &b, nullptr) == DSERR_UNSUPPORTED && !b);
    desc.dwFlags &= ~DSBCAPS_CTRL3D;
    CHECK(sound->CreateSoundBuffer(&desc, &b, nullptr) == DS_OK && b);
    DSBCAPS caps{};
    caps.dwSize = sizeof(caps);
    CHECK(b->GetCaps(&caps) == DS_OK && (caps.dwFlags & DSBCAPS_LOCSOFTWARE));
    CHECK(caps.dwBufferBytes == bytes);
    WAVEFORMATEX actual{};
    DWORD written = 0;
    CHECK(b->GetFormat(nullptr, 0, &written) == DS_OK && written == sizeof(actual));
    CHECK(b->GetFormat(&actual, sizeof(actual), nullptr) == DS_OK);
    CHECK(actual.nSamplesPerSec == format.nSamplesPerSec && actual.nChannels == format.nChannels);
    CHECK(b->SetFormat(&format) == DSERR_INVALIDCALL);
    return b;
}

void stereo_test(IDirectSoundBuffer* b, DWORD bytes, const Capture& capture)
{
    void *p1 = nullptr, *p2 = nullptr;
    DWORD n1 = 0, n2 = 0;
    CHECK(b->Lock(bytes, 1, &p1, &n1, &p2, &n2, 0) == DSERR_INVALIDPARAM);
    CHECK(b->Lock(0, bytes + 1, &p1, &n1, &p2, &n2, 0) == DSERR_INVALIDPARAM);
    CHECK(b->Lock(0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER) == DS_OK);
    CHECK(p1 && n1 == bytes && !p2 && !n2);
    CHECK(b->Lock(0, 4, &p1, &n1, nullptr, nullptr, 0) == DSERR_INVALIDCALL);
    for (DWORD i = 0; i < bytes / 4; i++) {
        static_cast<short*>(p1)[2 * i] = 16384;
        static_cast<short*>(p1)[2 * i + 1] = -8192;
    }
    CHECK(b->Unlock(p1, n1 + 1, p2, n2) == DSERR_INVALIDPARAM);
    CHECK(b->Unlock(p1, n1, p2, n2) == DS_OK);
    CHECK(b->Lock(bytes - 4, 8, &p1, &n1, &p2, &n2, 0) == DS_OK);
    CHECK(n1 == 4 && n2 == 4 && p1 && p2 && !std::memcmp(p1, p2, 4));
    CHECK(b->Unlock(p1, n1, p2, n2) == DS_OK);
    CHECK(b->Unlock(p1, n1, p2, n2) == DSERR_INVALIDCALL);
    CHECK(b->SetCurrentPosition(bytes - 1) == DSERR_INVALIDPARAM);
    CHECK(b->SetCurrentPosition(4) == DS_OK);
    DWORD play = 0, write = 0;
    CHECK(b->GetCurrentPosition(&play, &write) == DS_OK && play == 4 && write == 4);
    CHECK(b->Play(0, 0, DSBPLAY_LOOPING) == DS_OK);
    expect(capture, 500, -250);
    CHECK(b->GetCurrentPosition(&play, &write) == DS_OK);
    CHECK(play < bytes && write < bytes && play != write && !(play % 4) && !(write % 4));
    DWORD status = 0;
    CHECK(b->GetStatus(&status) == DS_OK && status == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING));
    CHECK(b->SetPan(DSBPAN_RIGHT) == DS_OK);
    expect(capture, 0, -250);
    CHECK(b->SetPan(DSBPAN_LEFT) == DS_OK);
    expect(capture, 500, 0);
    CHECK(b->SetPan(0) == DS_OK);
    CHECK(b->SetVolume(-2000) == DS_OK);
    expect(capture, 50, -25);
    LONG value = 0;
    CHECK(b->GetVolume(&value) == DS_OK && value == -2000);
    CHECK(b->GetPan(&value) == DS_OK && value == 0);
    CHECK(b->SetVolume(1) == DSERR_INVALIDPARAM);
    CHECK(b->SetPan(10001) == DSERR_INVALIDPARAM);
    CHECK(b->SetFrequency(1) == DSERR_INVALIDPARAM);
    DWORD freq = 0;
    CHECK(b->SetFrequency(22050) == DS_OK && b->GetFrequency(&freq) == DS_OK && freq == 22050);
    CHECK(b->SetFrequency(DSBFREQUENCY_ORIGINAL) == DS_OK && b->GetFrequency(&freq) == DS_OK &&
          freq == 48000);
    CHECK(b->SetVolume(DSBVOLUME_MIN) == DS_OK);
    expect(capture, 0, 0);
}

void mono_test(IDirectSoundBuffer* p, IDirectSoundBuffer* mono, IDirectSoundBuffer* stereo,
               const Capture& capture)
{
    void* ptr = nullptr;
    DWORD bytes = 0;
    CHECK(mono->Lock(0, 0, &ptr, &bytes, nullptr, nullptr, DSBLOCK_ENTIREBUFFER) == DS_OK);
    std::memset(ptr, 192, bytes);
    CHECK(mono->Unlock(ptr, bytes, nullptr, 0) == DS_OK);
    CHECK(mono->Play(0, 0, DSBPLAY_LOOPING) == DS_OK);
    expect(capture, 500, 500);
    CHECK(stereo->SetVolume(0) == DS_OK);
    expect(capture, 1000, 250);
    CHECK(stereo->Stop() == DS_OK);
    expect(capture, 500, 500);
    CHECK(p->Stop() == DS_OK);
    expect(capture, 0, 0);
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, 22050, 22050, 1, 8, 0};
    CHECK(p->SetFormat(&format) == DS_OK);
    CHECK(p->Play(0, 0, DSBPLAY_LOOPING) == DS_OK);
    expect(capture, 500, 500);
    CHECK(mono->Lock(0, 0, &ptr, &bytes, nullptr, nullptr, DSBLOCK_ENTIREBUFFER) == DS_OK);
    std::memset(ptr, 128, bytes);
    expect(capture, 500, 500);
    CHECK(mono->Unlock(ptr, bytes, nullptr, 0) == DS_OK);
    expect(capture, 0, 0);
    CHECK(mono->Stop() == DS_OK);
    CHECK(mono->SetCurrentPosition(bytes - 1) == DS_OK);
    CHECK(mono->Play(0, 0, 0) == DS_OK);
    expect(capture, 0, 0);
    DWORD status = 0;
    CHECK(mono->GetStatus(&status) == DS_OK && status == 0);
    CHECK(mono->Restore() == DS_OK);
}
} // namespace

int main(int argc, char** argv)
{
    IDirectSound* sound = nullptr;
    if (argc == 2 && std::strcmp(argv[1], "--missing") == 0) {
        CHECK(DirectSoundCreate(nullptr, &sound, nullptr) == DSERR_NODRIVER && !sound);
        return 0;
    }
    CHECK(DirectSoundCreate(nullptr, &sound, nullptr) == DS_OK && sound);
    void* result = nullptr;
    CHECK(sound->QueryInterface(IID_IDirectSound8, &result) == E_NOINTERFACE && !result);
    CHECK(sound->QueryInterface(IID_IDirectSound, &result) == DS_OK && result == sound);
    CHECK(sound->Release() == 1);
    DSCAPS caps{};
    CHECK(sound->GetCaps(&caps) == DSERR_INVALIDPARAM);
    caps.dwSize = sizeof(caps);
    CHECK(sound->GetCaps(&caps) == DS_OK && (caps.dwFlags & DSCAPS_EMULDRIVER));
    Capture capture;
    auto id = ra2_test_audio_id(sound);
    CHECK(id && SDL_SetAudioPostmixCallback(id, record, &capture));
    auto* p = primary(sound);
    constexpr DWORD size = 32772;
    auto* stereo =
        channel(sound, {WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0}, size, DSBCAPS_LOCSOFTWARE);
    stereo_test(stereo, size, capture);
    auto* mono =
        channel(sound, {WAVE_FORMAT_PCM, 1, 11025, 11025, 1, 8, 0}, 4096, DSBCAPS_GETCURRENTPOSITION2);
    CHECK(sound->Release() == 0);
    mono_test(p, mono, stereo, capture);
    CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
    CHECK(stereo->Release() == 0 && mono->Release() == 0 && p->Release() == 0);
    CHECK(SDL_WasInit(SDL_INIT_AUDIO) == 0);
    SDL_Quit();
    return 0;
}
