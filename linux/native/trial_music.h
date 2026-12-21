// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>
#include <windows.h>

class CCFileClass;

struct AudioStreamer;

namespace ra2::trial {
// Pause gameplay sounds independently of the optional music stream.
class PauseAudio {
    bool active = false;
public:
    void update(bool paused);
    ~PauseAudio() { update(false); }
};

// Use matching tracks from the selected game directory, or the generated score.
class Music {
public:
    explicit Music(bool mission_tracks = false);
    ~Music();
    Music(const Music&) = delete;
    Music& operator=(const Music&) = delete;
    void update(bool paused);
    void chapter(int number);
    bool playing() const;
    int count() const { return int(songs.size()); }
    int selected() const { return track; }
    const std::string& title(int index) const { return songs.at(index).title; }
    int seconds(int index) const { return songs.at(index).seconds; }

private:
    static INT_PTR CALLBACK process(HWND, UINT, WPARAM, LPARAM);
    static inline Music* current;
    DLGPROC previous = nullptr;
    struct Song {
        std::string title;
        int seconds;
        CCFileClass* local;
    };
    std::vector<Song> songs;
    int level = -1;
    int builtins = -1;
    bool scripted = false;
    static void score_action(int id);
    void select_tracks(int number);
    AudioStreamer* stream = nullptr;
    int track = -1;
    bool suspended = false;
    void play(int index);
    void stop();
    void suspend(bool pause);
};
} // namespace ra2::trial
