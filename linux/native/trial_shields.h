// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::factory {
struct Shield {
    int slot = -1;
    bool present = false, ready = false, targeting = false;
    int recharge = 0, blackout = 0;
    bool enabled() const { return slot >= 0; }
};

// The power plant grants the weapon to its owner. Look up the current
// instance each time since loading a saved game replaces every house.
Shield shield();
const char* aim_shield();
void choose_shield_targets();

struct AIShieldExercise {
    int stage = 0;
    bool input(bool paused, int saved);
    bool complete() const { return stage == 7; }
private:
    int hit = 0, remaining = 0, outage = 0, charge = 0;
};

struct ShieldExercise {
    int stage = 0;
    bool input(bool paused, int saved);
    bool complete() const { return stage == 20; }
private:
    int frame = 0, remaining = 0, outage = 0;
};
}
