// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include "always.h"
#include "audbag.h"
#include "auddev.h"
#include "audevent.h"
#include "audplay.h"
#include "ccfile.h"
#include "cd.h"
#include "ini.h"
#include "voc.h"
#include "components.h"
#include "library.h"
#include "theme_tracks.h"
#include "../native/game_archive.h"

extern HWND MainWindow;
extern int __fastcall FUN_00406B10(int enable);
extern void FUN_007510D0(INIClass&);
extern void Audio_Shutdown();
extern void Audio_Focus_Lose();
extern void Audio_Focus_Regain();
extern void Audio_Pause_Channels();
extern void Audio_Resume_Channels();
extern void AudioServiceAllEvents();
extern AudioDevice* AudioMainDevice;
extern int AudioEnabled, AudioEventsCount;
extern AudioIDXData* AudioIDX;
extern IDirectSound* GetDirectSoundObject();
SDL_AudioDeviceID ra2_test_audio_id(IDirectSound*);

#define CHECK(expr)                                                                                     \
    do {                                                                                                \
        if (!(expr)) {                                                                                  \
            std::fprintf(stderr, "%s:%d: %s (SDL: %s)\n", __FILE__, __LINE__, #expr, SDL_GetError());  \
            std::abort();                                                                               \
        }                                                                                               \
    } while (false)

namespace
{
struct Output {
    std::atomic<int> left{0}, right{0}, variation{0}, calls{0};
    std::atomic<int> frames{0}, rate{0};
};

void SDLCALL observe(void* user, const SDL_AudioSpec* spec, float* data, int bytes)
{
    auto& output = *static_cast<Output*>(user);
    if (spec->format != SDL_AUDIO_F32 || spec->channels != 2 || spec->freq <= 0 || bytes < 8) return;
    // Every synthetic section is a constant level. Checking its variation
    // prevents a non-silent waveform with a zero average from passing as silence.
    float variation = 0.f;
    for (int i = 2; i < bytes / 4; ++i) {
        const float delta = std::fabs(data[i] - data[i % 2]);
        if (delta > variation) variation = delta;
    }
    output.left = std::lround(1000 * data[0]);
    output.right = std::lround(1000 * data[1]);
    output.variation = std::lround(1000 * variation);
    output.rate = spec->freq;
    output.frames += bytes / int(sizeof(float) * 2);
    ++output.calls;
}

void expect(const Output& output, int left, int right, int timeout = 2000)
{
    const int start = output.calls, first_frame = output.frames;
    int last = start, matches = 0;
    // A low-priority audio server can take over six wall-clock seconds
    // to consume four seconds of PCM. Keep the original playback limits,
    // and bound both a stalled callback and the total wait separately.
    const auto began = SDL_GetTicks();
    const auto end = began + 4 * timeout;
    auto progress = began;
    while (SDL_GetTicks() < end) {
        if (auto* catalog = ra2::audio::Library::current()) catalog->poll();
        else AudioServiceAllEvents();
        // Ignore samples left in SDL's queue and transients during a fade.
        const int count = output.calls;
        if (count != last) {
            progress = SDL_GetTicks();
            last = count;
            if (1000LL * (output.frames - first_frame) > 1LL * timeout * output.rate) break;
            if (output.variation < 6 && std::abs(output.left - left) < 6 &&
                std::abs(output.right - right) < 6) {
                if (++matches == 3) return;
            } else {
                matches = 0;
            }
        } else if (SDL_GetTicks() - progress >= 2000) {
            break;
        }
        SDL_Delay(5);
    }
    std::fprintf(stderr, "expected %d,%d observed %d,%d variation %d after %d callbacks "
                         "(%d frames at %d Hz in %d ms), events %d\n",
                 left, right, output.left.load(), output.right.load(), output.variation.load(),
                 output.calls - start, output.frames - first_frame, output.rate.load(),
                 int(SDL_GetTicks() - began), AudioEventsCount);
    std::abort();
}

void sound_events(const Output& output)
{
    CCFileClass file("soundmd.ini");
    INIClass ini;
    CHECK(ini.Load(file));
    FUN_007510D0(ini);
    CHECK(VocArray.Count() == 2);
    const int first = VocClass::FindIndex("first");
    const int second = VocClass::FindIndex("SECOND");
    CHECK(first >= 0 && second >= 0);
    AudioController handle{};
    handle.Init();
    auto* event = VocClass::PlayGlobal(first, 1.f, AUDIO_PAN_CENTER, &handle);
    CHECK(event && event == handle.GetEvent());
    expect(output, 250, -125);
    // The original driver's logarithmic scale maps 50% to -10 dB and 25% to -20 dB.
    CHECK(VocClass::PlayGlobal(first, .5f, AUDIO_PAN_CENTER, &handle) == event);
    expect(output, 79, -40);
    AudioDeviceSetVolume(AudioMainDevice, AUDIO_VOLUME_MAX / 2);
    expect(output, 25, -13);
    AudioDeviceSetVolume(AudioMainDevice, AUDIO_VOLUME_MAX);
    CHECK(VocClass::PlayGlobal(first, 1.f, AUDIO_PAN_CENTER, &handle) == event);
    expect(output, 250, -125);
    CHECK(AudioEventsCount == 1);
    Audio_Pause_Channels();
    expect(output, 0, 0);
    Audio_Resume_Channels();
    expect(output, 250, -125);
    Audio_Focus_Lose();
    Audio_Focus_Lose();
    expect(output, 0, 0);
    Audio_Focus_Regain();
    expect(output, 0, 0);
    Audio_Focus_Regain();
    expect(output, 250, -125);
    // A second controller should mix the mono IMA sample with the looping
    // stereo PCM, and stopping it must leave the original event playing.
    AudioController overlay{};
    overlay.Init();
    CHECK(VocClass::PlayGlobal(second, 1.f, AUDIO_PAN_LEFT, &overlay));
    expect(output, 625, -125);
    CHECK(AudioEventsCount == 2);
    overlay.Stop();
    expect(output, 250, -125);
    CHECK(AudioEventsCount == 1 && handle.GetEvent() == event);
    CHECK(VocClass::PlayGlobal(second, 1.f, AUDIO_PAN_RIGHT, &handle));
    expect(output, 0, 375);
    handle.Stop();
    expect(output, 0, 0);
    CHECK(!AudioEventsCount && !handle.GetEvent());
    Free_Vocs();
}

void streaming(const Output& output)
{
    auto* stream = AudioStreamerCreate(AudioMainDevice, SECONDS(7));
    CHECK(stream);
    CHECK(!AudioStreamerPlayWAV(stream, "missing.wav", 1));
    CHECK(!AudioStreamerIsPlaying(stream));
    CHECK(AudioStreamerPlayWAV(stream, "track.wav", 1));
    CHECK(AudioStreamerIsPlaying(stream));
    const auto started = AudioStreamerEndTimeStamp(stream);
    expect(output, -250, 125);
    AudioStreamerPause(stream);
    AudioStreamerPause(stream);
    CHECK(!AudioStreamerIsPlaying(stream));
    expect(output, 0, 0);
    AudioStreamerResume(stream);
    CHECK(!AudioStreamerIsPlaying(stream));
    expect(output, 0, 0);
    AudioStreamerResume(stream);
    CHECK(AudioStreamerIsPlaying(stream));
    expect(output, -250, 125);
    // The last section is outside the four seconds loaded synchronously.
    expect(output, 125, 250, 6000);
    expect(output, 0, 0, 3000);
    // The driver's polling thread reports completion after the final silent
    // buffer, independently of the SDL postmix callback.
    const auto deadline = SDL_GetTicks() + 2000;
    while (AudioStreamerIsPlaying(stream) && SDL_GetTicks() < deadline) SDL_Delay(5);
    CHECK(!AudioStreamerIsPlaying(stream) && AudioStreamerEndTimeStamp(stream) > started);

    // Reuse the stream for a loose file with a different rate, width and
    // channel count. Both channels should receive the mono signal.
    CHECK(AudioStreamerPlayWAV(stream, "loose.wav", 0));
    expect(output, 500, 500);
    AudioStreamerStop(stream);
    CHECK(!AudioStreamerIsPlaying(stream));
    expect(output, 0, 0);
    AudioStreamerDestroy(stream);
}
void check_track(const char* name, bool valid, int duration)
{
    CCFileClass file(name);
    int seconds = -1;
    CHECK(!ra2::audio::validate_wave(file, seconds) && !file.Is_Open() && seconds == 0);
    CHECK(file.Open(FileClass::READ) && file.Seek(1, SEEK_SET) == 1);
    seconds = -1;
    CHECK(ra2::audio::validate_wave(file, seconds) == valid);
    CHECK(file.Is_Open() && file.Seek(0, SEEK_CUR) == 0 && seconds == duration);
}

void library(const std::string& mode)
{
    using namespace ra2::audio;
    ra2::game::Packages packages;
    packages.mount_core();
    if (mode == "classic") {
        // These helpers must work before the menu starts the mixer.
        CCINIClass ini;
        CHECK(load_themes(ini));
        CHECK(theme_file(ini, "Classic") == "Anthem.WAV");
        CHECK(theme_file(ini, "Empty").empty() && theme_file(ini, "Absent").empty());
        CHECK(theme_title(ini, "Classic").empty());
        check_track("Anthem.WAV", true, 2);
        check_track("Delta.WAV", true, 2);
        check_track("Cut.WAV", false, 0);
        check_track("Unsupported.WAV", false, 0);
        check_track("Short.WAV", false, 0);
    }
    {
        Library quiet(packages, false);
        CHECK(Library::current() == &quiet && quiet.items().empty());
        CHECK(!AudioMainDevice && !quiet.next(Kind::music));
        quiet.volume(Kind::music, 1.f);
        quiet.volume(Kind::sound, 1.f);
        quiet.volume(Kind::voice, 1.f);
    }
    CHECK(!Library::current());
    Library catalog(packages);
    CHECK(Library::current() == &catalog);
    if (mode == "classic") {
        CHECK(catalog.items().size() == 1 && catalog.items()[0].name == "Classic");
        CHECK(catalog.items()[0].seconds == 2 && catalog.play(Kind::music, "Classic"));
        return;
    }
    if (mode == "bad-md") {
        CHECK(catalog.items().empty());
        return;
    }
    if (mode == "silent") {
        CHECK(catalog.items().empty() && !catalog.play(0));
        CHECK(!AudioMainDevice && !catalog.playing(Kind::sound));
        catalog.stop();
        return;
    }
    const auto& items = catalog.items();
    CHECK(AudioMainDevice && GetDirectSoundObject());
    Output output;
    auto id = ra2_test_audio_id(GetDirectSoundObject());
    CHECK(id && SDL_SetAudioPostmixCallback(id, observe, &output));
    if (mode == "cache-fx") {
        auto listed = [&](const char* name) {
            for (const auto& item : items)
                if (item.kind == Kind::sound && item.name == name) return true;
            return false;
        };
        CHECK(!listed("Oversized") && !listed("Both"));
        // ALL locks every distinct sample, whereas RANDOM chooses just one.
        CHECK(!listed("Intro") && !listed("Outro") && !listed("HeldTail"));
        CHECK(items.size() == 4 && listed("Shared") && listed("PickOne") && listed("ShortFX") && listed("Spaced"));
        CHECK(catalog.play(Kind::sound, "Shared"));
        expect(output, -250, 125);
        // The short sample is packed immediately after the rejected one.
        CHECK(catalog.play(Kind::sound, "ShortFX"));
        expect(output, 250, -125);
        catalog.stop();
        expect(output, 0, 0);
        CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
        return;
    }
    if (mode == "loose-fx" || mode == "mixed-fx" || mode == "override-fx") {
        const bool mixed = mode != "loose-fx";
        CHECK(items.size() == (mixed ? 3u : 1u));
        CHECK(!catalog.play(Kind::sound, "Broken"));
        CHECK(catalog.play(Kind::sound, mixed ? "First" : "ClassicFX") && catalog.playing(Kind::sound));
        if (mode == "override-fx") expect(output, -250, -250);
        else expect(output, 250, -125);
        if (mixed) {
            // The 8-bit loose mono effect must not replace the bank. Switch
            // back to its IMA entry after playing the loose file.
            CHECK(catalog.play(Kind::sound, "LooseFX"));
            expect(output, 500, 500);
            CHECK(catalog.play(Kind::sound, "Second"));
            expect(output, 375, 375);
        } else {
            catalog.volume(Kind::sound, .5f);
            expect(output, 79, -40);
        }
        catalog.stop(Kind::sound);
        expect(output, 0, 0);
        CHECK(!catalog.playing(Kind::sound));
        CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
        return;
    }
    if (mode == "old-eva" || mode == "old-sound" || mode == "old-both") {
        const bool voices = mode != "old-sound", effects = mode != "old-eva";
        CHECK(items.size() == (voices ? 2u : 0u) + (effects ? 1u : 0u));
        CHECK(!catalog.play(Kind::voice, "ClassicEVA", 2));
        CHECK(catalog.play(Kind::voice, "ClassicEVA", 0) == voices);
        if (voices) {
            expect(output, 500, 500);
            CHECK(catalog.play(Kind::voice, "ClassicEVA", 1));
            expect(output, -250, -250);
            catalog.stop(Kind::voice);
        }
        CHECK(catalog.play(Kind::sound, "ClassicFX") == effects);
        if (effects) {
            CHECK(AudioIDX && AudioIDX->SampleCount == 1 && AudioIDX->FindSampleIndex("plain") == 0);
            CHECK(AudioIDX->Samples[0].ChunkSize == 0);
            expect(output, 250, -125);
        }
        catalog.stop();
        CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
        return;
    }
    const bool full = mode == "full";
    for (const auto& item : items)
        std::fprintf(stderr, "audio %d %s side %d\n", int(item.kind), item.name.c_str(), item.side);
    CHECK(items.size() == (full ? 7 : 5));
    CHECK(!catalog.play(items.size()) && !catalog.play(Kind::voice, "Signal", 2));
    CHECK(!catalog.play(Kind::music, "Missing") && !catalog.play(Kind::sound, "Broken"));
    CHECK(items[0].kind == Kind::music && items[0].name == "FirstTrack");
    CHECK(items[0].seconds == 2 && items[1].seconds == 2);
    {
        Library nested;
        CHECK(Library::current() == &catalog && nested.items().empty());
    }
    CHECK(catalog.next(Kind::music) && catalog.playing(Kind::music));
    expect(output, -125, 250);
    catalog.volume(Kind::music, .5f);
    expect(output, -40, 79);
    catalog.volume(Kind::music, -1.f);
    expect(output, 0, 0);
    catalog.volume(Kind::music, 2.f);
    expect(output, -125, 250);
    CHECK(catalog.next(Kind::music));
    expect(output, 125, 125);
    CHECK(catalog.next(Kind::music, -1));
    expect(output, -125, 250);
    CHECK(catalog.play(Kind::voice, "signal", 0) && catalog.playing(Kind::voice));
    expect(output, 375, 750);
    catalog.stop(Kind::music);
    expect(output, 500, 500);
    catalog.volume(Kind::voice, .5f);
    expect(output, 158, 158);
    catalog.volume(Kind::voice, 1.f);
    CHECK(catalog.play(Kind::voice, "Signal", 1));
    expect(output, -250, -250);
    CHECK(catalog.play(Kind::voice, "Alt", 2));
    expect(output, 375, 375);
    catalog.stop(Kind::voice);
    expect(output, 0, 0);
    if (full) {
        CHECK(catalog.play(Kind::sound, "first", 1) && catalog.playing(Kind::sound));
        expect(output, 250, -125);
        catalog.volume(Kind::sound, .5f);
        expect(output, 79, -40);
        catalog.volume(Kind::sound, 1.f);
        CHECK(catalog.next(Kind::sound));
        expect(output, 375, 375);
    }
    catalog.stop();
    expect(output, 0, 0);
    CHECK(!catalog.playing(Kind::voice) && !catalog.playing(Kind::music) && !catalog.playing(Kind::sound));
    CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
    // Keep all types active across destruction to exercise menu transitions.
    CHECK(catalog.play(0) && catalog.next(Kind::voice));
    if (full) CHECK(catalog.next(Kind::sound));
}
} // namespace

int main(int argc, char** argv)
{
    ra2::EngineComponents components;
    CHECK(components);
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("Audio playback", 100, 100, SDL_WINDOW_HIDDEN);
    CHECK(window);
    MainWindow = reinterpret_cast<HWND>(window);
    // The test bank lives in the working directory, with no removable media.
    const auto previous_disk = CD::Get_Required_Disk();
    CD::Set_Required_Disk(DISK_LOCAL);
    if (argc == 2) {
        library(argv[1]);
        CHECK(!ra2::audio::Library::current());
        if (std::string(argv[1]) == "full") {
            ra2::audio::Library again;
            CHECK(again.items().size() == 7 && again.play(0));
        }
    } else {
        CHECK(FUN_00406B10(1) && AudioEnabled);
        CHECK(AudioMainDevice && AudioIDX && AudioIDX->SampleCount == 2);
        CHECK(AudioIDX->FindSampleIndex("plain") == 1 && AudioIDX->FindSampleIndex("compressed") == 0);
        // A full-width IDX name has no trailing NUL in the record.
        AudioIDXEntry sample{};
        std::memcpy(sample.Name, "abcdefghijklmnop", sizeof(sample.Name));
        AudioIDXData one{};
        one.Samples = &sample;
        one.SampleCount = 1;
        CHECK(one.FindSampleIndex("ABCDEFGHIJKLMNOP") == 0);
        CHECK(one.FindSampleIndex("abcdefghijklmnopq") == -1);
        CHECK(one.FindSampleIndex("") == -1);
        Output output;
        const auto id = ra2_test_audio_id(GetDirectSoundObject());
        CHECK(id && SDL_SetAudioPostmixCallback(id, observe, &output));
        sound_events(output);
        streaming(output);
        CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
        Audio_Shutdown();
    }
    CD::Set_Required_Disk(previous_disk);
    CHECK(!AudioIDX && !AudioMainDevice && !GetDirectSoundObject());
    MainWindow = nullptr;
    SDL_DestroyWindow(window);
    SDL_Quit();
}
