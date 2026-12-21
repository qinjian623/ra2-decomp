// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include "trial_music.h"
#include "mission_music.h"
#include "always.h"
#include "audplay.h"
#include "linux_wave.h"
#include "ccfile.h"
#include "globals.h"
#include "goptions.h"
#include "sounddlg.h"
#include "window.h"
#include "../font/localization.h"

void Audio_Pause_Channels();
void Audio_Resume_Channels();
int Theme_Suspend();
void Theme_Resume();
extern AudioDevice* AudioMainDevice;
extern AudioAttribs *AudioScoreAttribs, *AudioFadeAttribs;

namespace ra2::trial {
namespace {
constexpr int list = 1328, start = 1329, halt = 1333;
constexpr const char* files[] = {"TRIAL01.WAV", "TRIAL02.WAV"};
}

void PauseAudio::update(bool paused)
{
    if (paused == active || !AudioMainDevice) return;
    active = paused;
    // The original Theme_Suspend/Resume pair controls the EVA streamer.
    if (paused) {
        Audio_Pause_Channels();
        Theme_Suspend();
    } else {
        Theme_Resume();
        Audio_Resume_Channels();
    }
}

Music::Music(bool mission_tracks) : scripted(mission_tracks)
{
    if (current) return;
    current = this;
    // Even with no output device a gameplay action must still complete.
    if (scripted) mission_score = score_action;
    if (!AudioMainDevice) return;
    chapter(0);
    if (songs.empty()) return;
    stream = AudioStreamerCreate(AudioMainDevice, SECONDS(6));
    if (!stream) return;
    AudioStreamerSetName(stream, "Trial music");
    AudioStreamerSetAttribs(stream, AudioScoreAttribs);
    AudioStreamerSetFadeAttribs(stream, AudioFadeAttribs);
    Options.Set_Score_Volume(Options.ScoreVolume, false);
    previous = window::set_sound_dialog(process);
}

void Music::chapter(int number)
{
    if (number == level || (level >= 0 && !stream)) return;
    level = number;
    auto* playing_file = track < 0 ? nullptr : songs[track].local;
    const int playing_builtin = track >= 0 && !playing_file ? track - builtins : -1;
    songs.clear();
    builtins = -1;
    select_tracks(number);
    if (!songs.empty()) std::printf("ra2: %d local music tracks\n", count());
    // Map actions name generated tracks, independently of the number of
    // local songs unlocked in the campaign's current chapter.
    if ((songs.empty() || scripted) && CCFileClass(files[0]).Is_Available(0) &&
        CCFileClass(files[1]).Is_Available(0)) {
        builtins = count();
        songs.push_back({"First light", 40, nullptr});
        songs.push_back({"Freight line", 32, nullptr});
    }
    // Keep the stream running when an earlier list entry unlocks. Restoring
    // a save from before the playing song became available must stop it.
    if (track < 0) return;
    if (playing_builtin >= 0 && builtins >= 0) {
        track = builtins + playing_builtin;
        return;
    }
    for (int i = 0; playing_file && i < count(); ++i) {
        if (songs[i].local == playing_file) {
            track = i;
            return;
        }
    }
    stop();
}

Music::~Music()
{
    if (current != this) return;
    if (scripted) mission_score = nullptr;
    current = nullptr;
    if (!stream) return;
    window::set_sound_dialog(previous);
    stop();
    AudioStreamerDestroy(stream);
}

void Music::suspend(bool pause)
{
    if (pause == suspended) return;
    if (pause) AudioStreamerPause(stream);
    else AudioStreamerResume(stream);
    suspended = pause;
}

void Music::stop()
{
    suspend(false);
    AudioStreamerStop(stream);
    track = -1;
}

void Music::play(int index)
{
    if (index < 0 || index >= count()) return;
    stop();
    auto* local = songs[index].local;
    if (local ? AudioStreamerPlayOpenedWAV(stream, *local) : AudioStreamerPlayWAV(stream, files[index - builtins], 1))
        track = index;
    Options.InGameMusic = track != -1;
}

void Music::score_action(int id)
{
    if (!current || id < 0 || id >= 2) return;
    if (SDL_getenv("RA2_TEST_SCORE_ACTION"))
        std::printf("ra2: mission score TRIAL%02d\n", id + 1);
    if (!current->stream || current->builtins < 0 || !Options.InGameMusic) return;
    const bool paused = current->suspended;
    current->play(current->builtins + id);
    if (paused && current->playing()) current->suspend(true);
}

bool Music::playing() const
{
    return stream && AudioStreamerIsPlaying(stream);
}

void Music::update(bool paused)
{
    if (!stream || songs.empty()) return;
    if (!Options.InGameMusic) {
        if (track != -1) stop();
        return;
    }
    if (track != -1) suspend(paused);
    if (paused || AudioStreamerIsPlaying(stream)) return;
    // Keep the play order local. It must never advance the game RNG.
    if (track == -1) play(Options.IsScoreShuffle ? SDL_rand(count()) : 0);
    else if (Options.IsScoreRepeat || count() == 1) play(track);
    else if (Options.IsScoreShuffle) play((track + 1 + SDL_rand(count() - 1)) % count());
    else play((track + 1) % count());
}

INT_PTR CALLBACK Music::process(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_COMMAND) {
        if ((LOWORD(w) == start && !HIWORD(w)) || (LOWORD(w) == list && HIWORD(w) == LBN_DBLCLK)) {
            current->play(SendDlgItemMessageA(window, list, LB_GETCURSEL, 0, 0));
            return TRUE;
        }
        if (LOWORD(w) == halt && !HIWORD(w)) {
            current->stop();
            Options.InGameMusic = false;
            return TRUE;
        }
    }
    const auto result = SoundControlsClass::Sound_Option_Dialog_Func(window, msg, w, l);
    if (msg == 0x497) {
        auto box = GetDlgItem(window, list);
        for (int i = 0; i < current->count(); ++i) {
            const auto& song = current->songs[i];
            char label[320];
            std::snprintf(label, sizeof(label), "%02d   %s   [%d:%02d]", i + 1, song.title.c_str(),
                          song.seconds / 60, song.seconds % 60);
            SendMessageA(box, LB_ADDSTRING, 0, LPARAM(song.local ? label : i18n::translate(label)));
        }
        SendMessageA(box, LB_SETCURSEL, current->track < 0 ? 0 : current->track, 0);
    }
    return result;
}
} // namespace ra2::trial
