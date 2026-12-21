// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "trial_naval.h"

namespace ra2::factory {
struct LanExercise {
    int stage = 0;
    bool input(bool host, bool field);
    void trace(bool host) const;
private:
    int head = 0, engineer_ready = 0, camera = 0;
    struct StartPosition { int id, x, y; };
    StartPosition origins[10]{};
    int ordered = 0;
    bool starting_orders(bool host);
    bool mixed_orders();
    LandingExercise landing_parties;
    bool surrendered = false, group_shields = false;
    int repairing = -1, defending = -1;
    bool service(bool host);
};
}
