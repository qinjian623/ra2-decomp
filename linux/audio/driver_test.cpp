// SPDX-License-Identifier: GPL-3.0-or-later
// Use the original wpaudio channel and DirectSound driver without initializing
// the game's archive loader. The only audio input is a generated 440 Hz tone.
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include "always.h"
#include "auddev.h"

extern int Audio_Open_Device();
extern void Audio_Close_Device();
extern AudioDevice* AudioMainDevice;
extern int audioInitialized;
extern AudioAttribs *Audio_Global_Levels, *AudioVoiceAttribs, *AudioScoreAttribs, *AudioSoundAttribs,
    *DAT_0087E74C, *AudioGroupAttribs2, *AudioFadeAttribs, *AudioGroupAttribs1;
extern IDirectSound* GetDirectSoundObject();
extern void* GetPrimaryBuffer();
SDL_AudioDeviceID ra2_test_audio_id(IDirectSound*);
HWND MainWindow;

void __fastcall AudioLevelWaitFade(AudioLevel*);
namespace {
AudioLevel* fading = nullptr;
int fade_callbacks = 0;
}

// This target only links the audio part of the engine. Do the same volume
// update that Call_Back performs via Audio_Update, counting the polls.
void Call_Back()
{
    if (fading) {
        ++fade_callbacks;
        AudioLevelUpdate(fading);
    }
}

#define CHECK(test)                                                                                      \
    do {                                                                                                 \
        if (!(test)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: %s (SDL: %s)\n", __FILE__, __LINE__, #test, SDL_GetError());    \
            std::abort();                                                                                \
        }                                                                                                \
    } while (false)

namespace
{
struct Output {
    std::atomic<int> peak{0}, callbacks{0};
};

void SDLCALL observe(void* user, const SDL_AudioSpec*, float* samples, int bytes)
{
    auto& output = *static_cast<Output*>(user);
    float peak = 0;
    for (int i = 0; i < bytes / 4; ++i) {
        const float magnitude = std::fabs(samples[i]);
        if (magnitude > peak) peak = magnitude;
    }
    output.peak = int(peak * 1000);
    ++output.callbacks;
}

void expect_audio(const Output& output, bool audible)
{
    const auto start = output.callbacks.load();
    const auto deadline = SDL_GetTicks() + 2000;
    while (SDL_GetTicks() < deadline) {
        const int peak = output.peak;
        if (output.callbacks >= start + 2 && (audible ? (peak > 300 && peak < 700) : peak == 0)) return;
        SDL_Delay(2);
    }
    std::fprintf(stderr, "expected %s, peak %d after %d SDL callbacks\n",
                 audible ? "440 Hz signal" : "silence", output.peak.load(), output.callbacks - start);
    std::abort();
}

void fade_wait()
{
    AudioLevel level{};
    AudioLevelInit(&level, AUDIO_LEVEL_MAX);
    AudioLevelSetDuration(&level, 128, AUDIO_LEVEL_MAX);
    fading = &level;
    fade_callbacks = 0;
    const auto start = AudioGetTime();
    AudioLevelAdjust(&level, AUDIO_LEVEL_MAX / 2);
    AudioLevelWaitFade(&level);
    const auto elapsed = AudioGetTime() - start;
    CHECK(level.level == level.newLevel && elapsed >= 60);
    CHECK(fade_callbacks > 0 && fade_callbacks <= 130);
    const int after = fade_callbacks;
    AudioLevelWaitFade(&level);
    CHECK(fade_callbacks == after);
    std::printf("ra2: 64 ms fade, %llu ms elapsed in %d callbacks\n",
                (unsigned long long)elapsed, after);
    fading = nullptr;
}

void unavailable()
{
    // A failed driver load goes through audioUnload, before any thread exists.
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "missing-driver", SDL_HINT_OVERRIDE));
    CHECK(AudioSetUp() == vNO_ERROR && !Audio_Open_Device());
    AudioCloseDown();
    CHECK(!AudioMainDevice && !GetDirectSoundObject() && !SDL_WasInit(SDL_INIT_AUDIO));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
}

void exercise()
{
    // Initialize the same attribute groups used by the game's service thread.
    AudioAttribs groups[8]{};
    AudioAttribs** slots[] = {&Audio_Global_Levels, &AudioVoiceAttribs, &AudioScoreAttribs,
                              &AudioSoundAttribs,   &DAT_0087E74C,      &AudioGroupAttribs2,
                              &AudioFadeAttribs,    &AudioGroupAttribs1};
    for (int i = 0; i < 8; ++i) {
        AudioAttribsInit(&groups[i]);
        *slots[i] = &groups[i];
    }
    CHECK(AudioSetUp() == vNO_ERROR && Audio_Open_Device());
    auto* device = AudioMainDevice;
    CHECK(device && device->channels == 16 && device->DefaultFormat.Rate == 22050);
    CHECK(device->DefaultFormat.BytesPerSecond == 88200);
    CHECK(GetPrimaryBuffer() && GetDirectSoundObject());
    const auto id = ra2_test_audio_id(GetDirectSoundObject());
    Output output;
    CHECK(id && SDL_SetAudioPostmixCallback(id, observe, &output));
    auto* channel = AudioDeviceGetChannel(device, AUDIO_CHANNEL_TYPE_STD);
    CHECK(channel);
    auto* sample = AudioCreateSample(device->DefaultFormat.BytesPerSecond);
    CHECK(sample && sample->Data);
    sample->Format = &device->DefaultFormat;
    auto* data = reinterpret_cast<short*>(sample->Data);
    for (int i = 0; i < sample->Bytes / 4; ++i) {
        const auto value = static_cast<short>(16384 * std::sin(6.283185307179586 * 440 * i / 22050));
        data[2 * i] = data[2 * i + 1] = value;
    }
    AudioChannelSetSample(channel, sample);
    CHECK(AudioChannelStart(channel) == vNO_ERROR);
    expect_audio(output, true);
    AudioChannelPause(channel);
    expect_audio(output, false);
    AudioChannelResume(channel);
    expect_audio(output, true);
    AudioChannelStop(channel);
    CHECK(!(channel->Control.Status & (mAUDIO_CTRL_PLAYING | mAUDIO_CTRL_PAUSED)) && !channel->sample);
    expect_audio(output, false);
    AudioSampleDestroy(sample);
    CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
    // Re-create the list while the mixer is live and re-open the device
    // without unloading the audio system in between.
    for (int i = 0; i < 8; ++i) {
        AudioSearch search{};
        CHECK(AudioDeviceDestroyAllChannels(device, AUDIO_CHANNEL_TYPE_ALL) == vNO_ERROR);
        CHECK(!device->channels && !AudioDeviceFirstChannel(device, &search));
        CHECK(AudioDeviceCreateChannels(device, 16) == 16);
        if (i % 2) {
            Audio_Close_Device();
            CHECK(!AudioMainDevice && !GetPrimaryBuffer() && GetDirectSoundObject());
            CHECK(Audio_Open_Device());
            device = AudioMainDevice;
            CHECK(device && device->channels == 16 && GetPrimaryBuffer());
        }
        SDL_Delay(7);
    }
    Audio_Close_Device();
    CHECK(!AudioMainDevice && !GetPrimaryBuffer());
    AudioCloseDown();
    CHECK(!audioInitialized && !GetDirectSoundObject() && !SDL_WasInit(SDL_INIT_AUDIO));
    for (auto* slot : slots)
        *slot = nullptr;
}
} // namespace

int main()
{
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    auto* window = SDL_CreateWindow("Audio driver test", 100, 100, SDL_WINDOW_HIDDEN);
    CHECK(window);
    MainWindow = reinterpret_cast<HWND>(window);
    InitAudioTimer();
    fade_wait();
    unavailable();
    exercise();
    exercise(); // Check driver shutdown and restart in the same process.
    MainWindow = nullptr;
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
