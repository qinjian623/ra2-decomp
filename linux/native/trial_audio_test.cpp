// SPDX-License-Identifier: GPL-3.0-or-later
// Measure the original engine's response to game orders on SDL's dummy mixer.
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <iterator>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "goptions.h"
#include "input_events.h"
#include "lan_mission_test.h"
#include "production_mission_test.h"
#include "saveload.h"
#include "tactical.h"
#include "unit.h"
#include "aircraft.h"
#include "infantry.h"
#include "warhead.h"
#include "cell.h"
#include "building.h"
#include "audbag.h"
#include "voc.h"
#include "vox.h"
#include "conquer.h"
#include <cstdlib>
#include "windlg.h"
#include "trial_music.h"
#include "taction.h"
#include <cstring>

namespace OwnerDraw { extern bool UseTemplateControls; }

extern int AudioEventsCount;
extern DynamicVectorClass<VoxClass*> VoxArray;
void __fastcall Speech_Enqueue(VoxClass*, int, int);
bool __fastcall Is_Speech_Finished(int index);
void Flush_Speech();
void __fastcall Speech_Stop(bool clear);
void Set_EVA_Index(int);
extern int DAT_00B1D4C8;
void Audio_Update();
IDirectSound* GetDirectSoundObject();
SDL_AudioDeviceID ra2_test_audio_id(IDirectSound*);

namespace {
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "trial_audio:%d frame %d: %s\n", __LINE__, Frame, #expr); return 1; } } while (false)

struct Output {
    std::atomic<int> peak{0}, silent{0};
    SDL_AudioDeviceID id = 0;
    static constexpr int no_probe = 32768;
    std::atomic<int> voice{no_probe}, matched{0}, cycles{0};
    bool positive = false; // Audio callback only.

    bool attach()
    {
        auto* device = GetDirectSoundObject();
        if (device) id = ra2_test_audio_id(device);
        return id && SDL_SetAudioPostmixCallback(id, observe, this);
    }
    ~Output()
    {
        if (id) SDL_SetAudioPostmixCallback(id, nullptr, nullptr);
    }

    static void SDLCALL observe(void* user, const SDL_AudioSpec* spec, float* data, int bytes)
    {
        if (spec->format != SDL_AUDIO_F32 || spec->channels != 2) return;
        auto& out = *static_cast<Output*>(user);
        float volume = 0;
        for (int i = 0; i < bytes / int(sizeof(float)); ++i)
            if (std::fabs(data[i]) > volume) volume = std::fabs(data[i]);
        const auto level = int(volume * 32768);
        if (level > out.peak) out.peak = level;
        if (level == 0) ++out.silent;
        else out.silent = 0;
        const int expected = out.voice;
        if (expected == 0) {
            // Count rising turns on the left channel, ignoring quiet tails.
            // This is independent of the SDL device's sample rate and buffer size.
            int count = 0;
            for (int i = 0; i < bytes / int(sizeof(float)); i += 2) {
                if (data[i] < -1.f/128) out.positive = false;
                else if (data[i] > 1.f/128 && !out.positive) {
                    out.positive = true;
                    ++count;
                }
            }
            out.cycles += count;
        } else if (expected != no_probe) {
            // The local samples are constant, including their sign. Require
            // complete matching stereo buffers rather than a single peak.
            bool flat = bytes >= 8;
            for (int i = 0; flat && i < bytes / int(sizeof(float)); ++i)
                flat = std::fabs(data[i] * 32768 - expected) < 128;
            if (flat) ++out.matched;
            else out.matched = 0;
        }
    }

    bool hear_voice()
    {
        const auto until = SDL_GetTicks() + 2500;
        while (SDL_GetTicks() < until) {
            Audio_Update();
            if (matched >= 3) return true;
            SDL_Delay(5);
        }
        return false;
    }

    int music_peak()
    {
        peak = 0;
        silent = 0;
        const auto until = SDL_GetTicks() + 340;
        while (SDL_GetTicks() < until) {
            Audio_Update();
            SDL_Delay(6);
        }
        return peak.load();
    }

    // Keep the engine score and sample queues moving while we wait for
    // all in-flight sound events and the SDL output queue to finish.
    int measure()
    {
        silent = 0;
        const auto until = SDL_GetTicks() + 3000;
        while (SDL_GetTicks() < until) {
            Audio_Update();
            if (!AudioEventsCount && !Is_Speaking() && silent >= 5) return peak.exchange(0);
            SDL_Delay(5);
        }
        return -1;
    }
};

struct ScoreDialog {
    static constexpr int pages[] = {181, 181, 3003, 3003, 184, 184, 184, 184, 184, 3003, 181};
    static inline int step, rows, selection, last_page;
    static inline Output* output;
    static inline Uint64 deadline;

    static void key(HWND target, SDL_Scancode scan)
    {
        SetFocus(target);
        if (!target || GetFocus() != target || !ra2::events::push_key(scan)) {
            std::fprintf(stderr, "music options: cannot send key at step %d\n", step);
            std::abort();
        }
    }

    static void CALLBACK respond(HWND, UINT, UINT_PTR, DWORD)
    {
        if (SDL_GetTicks() > deadline) {
            std::fprintf(stderr, "music options timed out, step %d, dialog %d\n", step, WS_Top_Window_ID());
            std::abort();
        }
        if (step >= int(std::size(pages))) return;
        const int id = pages[step];
        auto dialog = WS_Find_Dialog(id);
        if (!dialog || WS_Top_Window_ID() != id || !IsWindowVisible(dialog) || !GetWindowLongA(dialog, DWL_USER)) return;
        // Display_Dialog clears queued input when a new page is shown.
        if (id != last_page) { last_page = id; return; }
        switch (step) {
        case 0: key(dialog, SDL_SCANCODE_RETURN); break;
        case 1: SendMessageA(GetDlgItem(dialog, 1313), BM_CLICK, 0, 0); break;
        case 2: key(GetDlgItem(dialog, 1322), SDL_SCANCODE_RETURN); break;
        case 3: SendMessageA(GetDlgItem(dialog, 1325), BM_CLICK, 0, 0); break;
        case 4:
            if (SendDlgItemMessageA(dialog, 1328, LB_GETCOUNT, 0, 0) != rows) return;
            SendMessageA(GetDlgItem(dialog, 1333), BM_CLICK, 0, 0);
            break;
        case 5:
            if (Options.InGameMusic || output->silent < 5) return;
            key(GetDlgItem(dialog, 1327), SDL_SCANCODE_RETURN);
            break;
        case 6:
            // Enter on a slider or on an empty selection must not play.
            if (Options.InGameMusic) return;
            SendDlgItemMessageA(dialog, 1328, LB_SETCURSEL, -1, 0);
            key(GetDlgItem(dialog, 1328), SDL_SCANCODE_RETURN);
            break;
        case 7:
            if (Options.InGameMusic || SendDlgItemMessageA(dialog, 1328, LB_GETCURSEL, 0, 0) != LB_ERR) return;
            output->peak = 0;
            SendDlgItemMessageA(dialog, 1328, LB_SETCURSEL, selection, 0);
            key(GetDlgItem(dialog, 1328), SDL_SCANCODE_RETURN);
            break;
        case 8:
            if (!Options.InGameMusic || output->peak < 1000) return;
            key(GetDlgItem(dialog, 1328), SDL_SCANCODE_ESCAPE);
            break;
        case 9:
        case 10:
            key(dialog, SDL_SCANCODE_ESCAPE);
            break;
        }
        ++step;
    }

    static bool run(Output& out, int count, int song = 1)
    {
        step = last_page = 0;
        selection = song;
        rows = count;
        output = &out;
        deadline = SDL_GetTicks() + 8000;
        if (!SetTimer(MainWindow, 125, 30, respond)) return false;
        const auto frame = Frame;
        const bool templates = OwnerDraw::UseTemplateControls;
        OwnerDraw::UseTemplateControls = true;
        SpecialDialog = SDLG_OPTIONS;
        Ingame_Menu_Dialog();
        OwnerDraw::UseTemplateControls = templates;
        KillTimer(MainWindow, 125);
        return step == int(std::size(pages)) && Frame == frame && SpecialDialog == SDLG_NONE &&
               !WS_Find_Dialog(184) && !WS_Find_Dialog(3003) && !WS_Find_Dialog(181);
    }
};

// Exercise the engine parser and action dispatcher, not only the audio API.
bool play_action(const char* fields)
{
    char row[96];
    std::snprintf(row, sizeof(row), "1,%s,0,0,0,0,A", fields);
    TActionClass action;
    std::strtok(row, ",");
    action.Read_INI();
    return action(PlayerPtr, nullptr, nullptr, Cell(0, 0));
}

int mission_sound_test(Output& out)
{
    Speech_Stop(true);
    Options.Set_Voice_Volume(0.f, false);
    Options.Set_Sound_Volume(1.f, false);
    CHECK(out.measure() >= 0);
    CHECK(play_action("19,7,Signal"));
    const int fx = out.measure();
    CHECK(fx > 1000);
    Options.Set_Sound_Volume(0.f, false);
    CHECK(play_action("19,7,Signal") && out.measure() == 0);
    Options.Set_Voice_Volume(1.f, false);
    CHECK(play_action("21,6,EVA_UnitReady"));
    const int voice = out.measure();
    CHECK(voice > 1000);
    Options.Set_Voice_Volume(0.f, false);
    CHECK(play_action("21,6,EVA_UnitReady") && out.measure() == 0);
    Options.Set_Score_Volume(1.f, false);
    Options.InGameMusic = false;
    ra2::trial::Music music(true);
    CHECK(music.count() == 2);
    CHECK(play_action("20,0,1") && !Options.InGameMusic && !music.playing() && music.selected() < 0);
    Options.InGameMusic = true;
    CHECK(play_action("20,0,1") && music.selected() == 1);
    const int second = out.music_peak();
    CHECK(second > 1000 && play_action("20,0,0") && music.selected() == 0);
    const int first = out.music_peak();
    CHECK(first > 1000);
    Options.Set_Score_Volume(0.f, false);
    CHECK(play_action("20,0,1") && music.selected() == 1);
    CHECK(out.measure() >= 0 && out.music_peak() == 0);
    std::printf("Mission sound %d, speech %d, music %d %d and separate volume controls OK\n",
                fx, voice, second, first);
    return 0;
}

int score_test(Output& out)
{
    Options.Set_Sound_Volume(0, false);
    Options.Set_Score_Volume(1, false);
    Options.InGameMusic = true;
    Options.Set_Shuffle(false);
    ra2::trial::Music music;
    CHECK(music.count() >= 2);
    for (int i = 0; i < music.count(); ++i)
        std::printf("score-track %d %d %s\n", i + 1, music.seconds(i), music.title(i).c_str());
    music.update(false);
    CHECK(music.selected() == 0);
    const int intro = out.music_peak();
    CHECK(intro > 1000);
    music.update(true);
    CHECK(out.measure() >= 0 && out.music_peak() == 0 && out.silent >= 5);
    music.update(false);
    const int resumed = out.music_peak();
    CHECK(resumed > 1000);
    Options.Set_Score_Volume(0, false);
    CHECK(out.measure() >= 0 && out.music_peak() == 0 && out.silent >= 5);
    Options.Set_Score_Volume(1, false);
    CHECK(ScoreDialog::run(out, music.count()) && music.selected() == 1);
    const int second = out.music_peak();
    CHECK(Options.InGameMusic && second > 1000);
    CHECK(Save_Game("score.sav", L"Music test", false));
    CHECK(reset_production_mission("score.sav"));
    music.update(false);
    CHECK(out.music_peak() > 1000);
    if (music.count() > 2) {
        music.chapter(2);
        CHECK(music.count() == 4 && music.title(0) == "Crossing" &&
              music.selected() == 2 && music.title(2) == "Lantern" && music.playing());
        music.chapter(1);
        CHECK(music.count() == 3 && music.selected() == 1 && music.playing());
        // Automatic advance and wraparound must reuse the same still-open
        // archive handles, even after the save has reset the scenario.
        Options.IsScoreRepeat = false;
        for (int expected : {2, 0}) {
            const auto end = SDL_GetTicks() + 5500;
            while (music.playing() && SDL_GetTicks() < end) {
                Audio_Update();
                SDL_Delay(12);
            }
            music.update(false);
            CHECK(music.selected() == expected && out.music_peak() > 1000);
        }
        music.chapter(2);
        CHECK(music.selected() == 1);
        CHECK(ScoreDialog::run(out, music.count(), 0) && music.selected() == 0);
        music.chapter(1);
        CHECK(music.selected() == -1 && !music.playing());
        music.update(false);
        CHECK(music.selected() == 0 && music.title(0) != "Crossing" && out.music_peak() > 1000);
    }
    std::printf("Trial music peaks %d %d %d, pause, resume, mute, stop and play OK\n", intro, resumed, second);
    return 0;
}

int announcement(Output& out, int side, const char* event, int level, bool pause = false)
{
    Speech_Stop(true);
    CHECK(out.measure() >= 0);
    Set_EVA_Index(side);
    out.cycles = 0;
    out.matched = 0;
    out.voice = level;
    VoxClass::Play(event);
    CHECK(Is_Speaking());
    if (level) {
        CHECK(out.hear_voice());
        if (pause) {
            ra2::trial::PauseAudio feedback;
            feedback.update(true);
            SDL_Delay(90);
            CHECK(out.music_peak() == 0 && out.silent >= 5);
            out.matched = 0;
            feedback.update(false);
            CHECK(out.hear_voice());
        }
    } else {
        // The generated InsufficientFunds line has two decaying sweeps
        // (roughly 80 cycles before the quiet tails are discarded).
        const int peak = out.measure(), cycles = out.cycles;
        std::printf("EVA synthetic side %d: peak %d, cycles %d\n", side, peak, cycles);
        CHECK(peak > 3000 && peak < 12000 && cycles >= 45 && cycles <= 90);
    }
    out.voice = Output::no_probe;
    Speech_Stop(true);
    return 0;
}

int voices_test(Output& out, const char* variant)
{
    const int original = DAT_00B1D4C8;
    Options.InGameMusic = false;
    Options.Set_Score_Volume(0, false);
    Options.Set_Sound_Volume(0, false);
    Options.Set_Voice_Volume(1, false);
    constexpr auto complete = "EVA_ConstructionComplete";
    constexpr auto funds = "EVA_InsufficientFunds";
    if (!std::strcmp(variant, "md")) {
        CHECK(!announcement(out, 0, complete, 16384, true));
        CHECK(!announcement(out, 1, complete, -16384));
        CHECK(!announcement(out, 2, complete, 24576));
        CHECK(!announcement(out, 0, funds, 0)); // No local entry for this event.
    } else if (!std::strcmp(variant, "base")) {
        CHECK(!announcement(out, 0, funds, -24576));
        CHECK(!announcement(out, 1, funds, 0)); // Missing WAV.
        CHECK(!announcement(out, 2, funds, 0)); // Truncated WAV.
    } else {
        CHECK(!std::strcmp(variant, "fallback"));
        CHECK(!announcement(out, 1, funds, 16384));
        CHECK(!announcement(out, 0, funds, 0)); // No Allied field.
    }
    Set_EVA_Index(original);
    std::printf("ra2: local EVA playback OK (%s)\n", variant);
    return 0;
}

int effect(Output& out, const char* name, int level, int min_cycles = 0, int max_cycles = 0)
{
    const int id = VocClass::FindIndex(name);
    CHECK(id >= 0);
    out.cycles = 0;
    out.matched = 0;
    out.voice = level;
    CHECK(VocClass::PlayGlobal(id, 1.f, 0x2000));
    const bool matched = level && out.hear_voice();
    const int peak = out.measure(), cycles = out.cycles;
    out.voice = Output::no_probe;
    std::printf("Effect %s: expected %d, peak %d, cycles %d\n", name, level, peak, cycles);
    CHECK(peak > 2000);
    if (level) {
        CHECK(matched);
    } else {
        // The generated pitch sweeps have different lengths and cycle counts.
        // A missing, silent or unrelated local sample must not pass this check.
        CHECK(peak < 12000 && cycles >= min_cycles && cycles <= max_cycles);
    }
    return 0;
}

int effects_test(Output& out, const char* variant)
{
    Speech_Stop(true);
    Options.InGameMusic = false;
    Options.Set_Score_Volume(0, false);
    Options.Set_Voice_Volume(0, false);
    CHECK(out.measure() >= 0);
    // Play the options dialog's GenericBeep once while muted.
    Options.Set_Sound_Volume(0, true);
    CHECK(out.measure() == 0);
    Options.Set_Sound_Volume(1, false);
    if (!std::strcmp(variant, "fallback") || !std::strcmp(variant, "mixed")) {
        CHECK(!effect(out, "Click", 0, 20, 46));    // Incomplete IDX or split IDX/BAG.
        CHECK(!effect(out, "Signal", 0, 90, 150));  // Missing event.
        CHECK(!effect(out, "Deny", 0, 15, 35));     // Truncated WAV.
    } else {
        // Constant levels survive an incorrect playback rate. Also check
        // the engine's installed format before listening to the SDL mix.
        const bool md = !std::strcmp(variant, "md");
        auto* bank = AudioIDXData::Instance;
        CHECK(bank);
        const int id = bank->FindSampleIndex(md ? "Signal" : "Click");
        CHECK(id >= 0);
        AudioFormat format{};
        bank->GetSampleInformation(id, &format);
        CHECK(format.Rate == 11025 && format.Channels == 1);
        if (md) {
            CHECK(format.Compression == AUDIO_COMPRESS_IMA_ADPCM && format.BlockSize == 256);
        } else {
            CHECK(format.Compression == AUDIO_COMPRESS_NONE && format.SampleWidth == 1);
        }
        CHECK(!effect(out, "Click", 16384)); // Loose WAV overrides the BAG entry.
        CHECK(!effect(out, "Signal", -16384));
        CHECK(!effect(out, "Deny", 20480));
        CHECK(!effect(out, "Break", 24576));
        CHECK(!effect(out, "Ready", -24576));
    }
    CHECK(!effect(out, "Construct", -20480));
    std::printf("ra2: local effects playback OK (%s)\n", variant);
    return 0;
}

bool click(const Coord& coord)
{
    Point2D pixel;
    return TacticalMap->Coord_To_Pixel(coord, pixel) &&
           ra2::events::push_click(SDL_Point{pixel.X + TacticalRect.X, pixel.Y + TacticalRect.Y});
}
}

int trial_score_test()
{
    Output out;
    CHECK(out.attach());
    for (int i = 0; i < 5; ++i) CHECK(ra2::factory::step());
    const char* variant = std::getenv("RA2_TEST_EVA");
    const char* effects = std::getenv("RA2_TEST_LOCAL_EFFECTS");
    const bool test_effects = effects && !std::strcmp(effects, "1");
    // The split-bank fixture only needs the effects mixer.
    if (test_effects && variant && !std::strcmp(variant, "mixed")) return effects_test(out, variant);
    CHECK(!score_test(out));
    std::puts("ra2: local score playback OK");
    // The test above has loaded a saved game and destroyed its music stream.
    if (variant) CHECK(!voices_test(out, variant));
    if (test_effects) CHECK(!effects_test(out, variant ? variant : "md"));
    return 0;
}

int trial_audio_scout()
{
    Output out;
    CHECK(out.attach());
    int peaks[3] = {}, move = 0;
    for (int n = 0; n < 3; ++n) {
        if (n) CHECK(reset_skirmish_mission());
        Options.Set_Sound_Volume(n * 0.5f, false);
        while (Frame < 4) CHECK(step_lan_mission() == LanMissionStatus::playing);
        CHECK(out.measure() == 0 && Units.Count() == 2);
        CHECK(click(Units[0]->PositionCoord));
        while (Frame < 9) CHECK(step_lan_mission() == LanMissionStatus::playing);
        CHECK(Units[0]->IsSelected);
        peaks[n] = out.measure();
        if (n == 1) {
            CHECK(click(Cell(16, 18).As_Coord()));
            while (Frame < 15) CHECK(step_lan_mission() == LanMissionStatus::playing);
            CHECK(Units[0]->Get_Mission() == MISSION_MOVE);
            move = out.measure();
            CHECK(move > 1000);
        }
    }
    CHECK(peaks[0] == 0 && peaks[2] > 4000);
    // The engine maps 50% to -10 dB (about 32% of the original amplitude).
    CHECK(peaks[1] > peaks[2] / 4 && peaks[1] < peaks[2] / 2);
    // A load must restore selection and leave the next voice and weapon cues usable.
    CHECK(Save_Game("audio.sav", L"Scout sound test", false));
    CHECK(reset_skirmish_mission("audio.sav"));
    while (Frame < 14) CHECK(step_lan_mission() == LanMissionStatus::playing);
    CHECK(Units[0]->IsSelected);
    CHECK(click(Units[1]->PositionCoord));
    while (Frame < 20) CHECK(step_lan_mission() == LanMissionStatus::playing);
    const int attack = out.measure();
    while (Frame < 52) CHECK(step_lan_mission() == LanMissionStatus::playing);
    const int pulse = out.measure();
    CHECK(Units[1]->Strength < 120 && attack > 1000 && pulse > 1000);
    std::printf("Scout sound peaks at 0/50/100%%: %d %d %d, move %d, attack %d, fire %d\n",
                peaks[0], peaks[1], peaks[2], move, attack, pulse);
    // Silence the weapon sound so the last shot cannot mask a missing explosion.
    auto* shot = VocClass_From_Name("Pulse");
    CHECK(shot && shot->Voc);
    shot->Voc->Audio_Event_Type_Set_Volume(0);
    while (Frame < 180) CHECK(step_lan_mission() == LanMissionStatus::playing);
    const int quiet = out.measure();
    auto status = LanMissionStatus::playing;
    while (Frame < 400 && status == LanMissionStatus::playing) status = step_lan_mission();
    CHECK(status == LanMissionStatus::won || status == LanMissionStatus::lost || status == LanMissionStatus::draw);
    const int destroyed = out.measure();
    CHECK(quiet == 0 && Units.Count() <= 1 && destroyed > 1000);
    std::printf("Muted weapon peak %d, vehicle explosion %d\n", quiet, destroyed);
    return 0;
}

namespace ra2::factory {
int aircraft_volume(AircraftClass* scout)
{
    Output out;
    CHECK(out.attach());
    Options.Set_Score_Volume(0, false);
    Options.Set_Voice_Volume(0, false);
    CHECK(out.measure() >= 0);
    int peaks[3] = {};
    for (int n = 0; n < 3; ++n) {
        Options.Set_Sound_Volume(n * 0.5f, false);
        if (n) {
            CHECK(events::push_click(SDL_Point{310, 235}, SDL_BUTTON_RIGHT));
            for (int i = 0; i < 3; ++i) CHECK(step());
            CHECK(!scout->IsSelected && out.measure() >= 0);
        }
        CHECK(click(scout->PositionCoord));
        for (int i = 0; i < 4; ++i) CHECK(step());
        CHECK(scout->IsSelected);
        peaks[n] = out.measure();
    }
    std::printf("Aircraft selection peaks %d %d %d\n", peaks[0], peaks[1], peaks[2]);
    CHECK(!peaks[0] && peaks[2] > 4000);
    CHECK(peaks[1] > peaks[2] / 4 && peaks[1] < peaks[2] / 2);
    return 0;
}
}

int trial_audio_factory()
{
    using namespace ra2::factory;
    // Replace a queued production announcement with a higher priority one
    // without depending on when the audio callback finishes a sample.
    CHECK(VoxArray.Count() >= 2);
    Flush_Speech();
    Speech_Enqueue(VoxArray[0], 0, 1);
    CHECK(!Is_Speech_Finished(0));
    Speech_Enqueue(VoxArray[1], 0, 2);
    CHECK(Is_Speech_Finished(0) && !Is_Speech_Finished(1));
    Flush_Speech();
    CHECK(Is_Speech_Finished(1));
    Output out;
    CHECK(out.attach());
    Options.Set_Sound_Volume(0, false);
    Options.Set_Voice_Volume(1.f, false);
    for (int i = 0; i < 4; ++i) CHECK(step());
    CHECK(order(Item::barracks) && !order(Item::barracks));
    const int begin = out.measure();
    CHECK(begin > 1000);
    for (int i = 0; i < 6; ++i) CHECK(step());
    CHECK(cancel(Item::barracks));
    const int canceled = out.measure();
    CHECK(canceled > 1000);
    for (int i = 0; i < 6; ++i) CHECK(step());
    Options.Set_Voice_Volume(.5f, false);
    CHECK(order(Item::barracks));
    const int lower = out.measure();
    CHECK(lower > 0 && lower < begin);
    Options.Set_Voice_Volume(1.f, false);
    for (int i = 0; i < 6; ++i) CHECK(step());
    CHECK(suspend(Item::barracks));
    const int hold = out.measure();
    CHECK(hold > 1000);
    for (int i = 0; i < 6; ++i) CHECK(step());
    Options.Set_Voice_Volume(0, false);
    CHECK(order(Item::barracks));
    const int muted = out.measure();
    CHECK(muted == 0);
    Options.Set_Voice_Volume(1.f, false);
    while (state().ready == Item::none && Frame < 300) CHECK(step());
    CHECK(state().ready == Item::barracks && step());
    CHECK(Is_Speaking());
    const auto limit = SDL_GetTicks() + 2000;
    while (out.peak < 1000 && SDL_GetTicks() < limit) {
        Audio_Update();
        SDL_Delay(3);
    }
    const int complete = out.peak;
    CHECK(complete > 1000);
    ra2::trial::PauseAudio feedback;
    feedback.update(true);
    feedback.update(true);
    SDL_Delay(90);
    CHECK(out.music_peak() == 0 && out.silent >= 5);
    feedback.update(false);
    const int resumed = out.measure();
    CHECK(resumed > 1000);
    std::printf("EVA order 0/50/100%%: %d %d %d, canceled %d, hold %d, completed %d, resumed %d\n",
                muted, lower, begin, canceled, hold, complete, resumed);
    Options.Set_Voice_Volume(0, false);
    Options.Set_Sound_Volume(1.f, false);
    CHECK(place(13, 19));
    // Let the construction cue play before the building's opening animation
    // ends. An unthrottled test can finish it in one audio service interval.
    for (int i = 0; i < 3; ++i) CHECK(step());
    const int build = out.measure();
    CHECK(build > 1000);
    for (int i = 0; i < 23; ++i) CHECK(step());
    CHECK(order(Item::infantry));
    while (state().offers[int(Item::infantry)].deployed == 0 && Frame < 320) CHECK(step());
    CHECK(Infantry.Count() == 1);
    for (int i = 0; i < 12; ++i) CHECK(step());
    const int trained = out.measure();
    auto* warhead = WarheadTypeClass::From_Name("TestImpact");
    int damage = 500;
    CHECK(warhead && Infantry[0]->Take_Damage(damage, 0, warhead, nullptr, true) == RESULT_DESTROYED);
    const int infantry = out.measure();
    CHECK(trained > 1000 && infantry > 1000);
    CHECK(order(Item::refinery));
    while (state().ready == Item::none && Frame < 540) CHECK(step());
    CHECK(state().ready == Item::refinery && place(16, 22));
    while (!state().offers[int(Item::harvester)].deployed && Frame < 600) CHECK(step());
    CHECK(state().offers[int(Item::harvester)].deployed == 1);
    for (int i = 0; i < 30; ++i) CHECK(step());
    const int refinery = out.measure();
    CHECK(harvest());
    for (int i = 0; i < 6; ++i) CHECK(step());
    const int gather = out.measure();
    CHECK(refinery > 1000 && gather > 1000);
    std::printf("Barracks peak %d, training %d, infantry death %d, refinery %d, mining order %d\n",
                build, trained, infantry, refinery, gather);
    auto* barracks = Map[Cell(13, 19)].Cell_Building();
    damage = 5000;
    CHECK(barracks && barracks->Take_Damage(damage, 0, warhead, nullptr, true) == RESULT_DESTROYED);
    for (int i = 0; i < 8; ++i) CHECK(step());
    const int wreck = out.measure();
    CHECK(wreck > 1000);
    std::printf("Building destroyed %d\n", wreck);
    CHECK(!mission_sound_test(out));
    return score_test(out);
}
