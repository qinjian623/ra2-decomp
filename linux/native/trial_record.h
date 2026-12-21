// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pixels.h"
#include "replay_camera.h"
#include <windows.h>

class EventClass;
namespace ra2::trial {
bool match_order(const EventClass& order);
// The session's native RECORD.BIN stream starts and stops at game-loop
// boundaries. Trial setup and the destination path belong to the launcher.
class Recording {
    enum class Mode { off, record, play };
    Mode mode = Mode::off;
    int size = 0, position = 0, ticks = 0;
    char filename[16]{};
    bool test = false, early_exit = false, more = false;
    static constexpr int rates[] = {5, 10, 12, 15, 20, 30, 45, 60};
    int rate = 3; // Normal speed, 15 simulation ticks per second.
    int pause_test = 0;
    void trace() const;
public:
    ReplayCamera camera;
    Recording() = default;
    Recording(const Recording&) = delete;
    Recording& operator=(const Recording&) = delete;
    ~Recording();
    bool start(bool self_test, int chapter = 1);
    bool active() const { return mode != Mode::off; }
    bool playback() const { return mode == Mode::play; }
    bool complete() const { return playback() && position == size; }
    bool continuing() const { return complete() && more; }
    void change_rate(int direction);
    int frames_per_second() const { return rates[rate]; }
    bool after_step();
    bool finish();
    enum class Panel { scout, factory, sidebar };
    void draw(pixels::Canvas panel, Panel layout, bool paused, const char* notice, bool ended = false) const;
    bool exercise(bool paused, bool outcome, bool factory, bool battle, bool skirmish, bool field);
};
} // namespace ra2::trial
