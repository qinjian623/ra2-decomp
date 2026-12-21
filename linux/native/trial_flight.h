// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::factory {
// Give the same orders in the replay and cross-process save tests.
bool launch_test_aircraft();

struct AirBattleExercise {
    int stage = 0;
    bool input(bool paused, int saved, const char* outcome);
    bool complete() const { return stage == 16; }
private:
    int previous_credits = 0, x = 0, y = 0, z = 0;
    bool intercepted = false;
    bool mined = false, paid = false, attacked = false, damaged = false, ai_attacked = false;
};
struct FlightExercise {
    int stage = 0;
    bool input(bool paused, int saved, bool engine_sidebar);
    bool complete() const { return stage == 16; }
private:
    int x = 0, y = 0, z = 0, produced = -1;
};
}
