// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "production_mission_test.h"

// Start GAME_SKIRMISH with one human and one to seven AIs.
// The callback begins at frame zero, before deployment.
// No callback runs the headless tests.
int run_base_mission(int (*play)() = nullptr);
bool reset_base_mission(const char *save = nullptr, int seed = 12345);
int generate_battlefield();

namespace ra2::factory {
struct Base {
    // Map cell of the yard, mobile constructor or another surviving building.
    // Both coordinates are zero if none remain.
    int x = 0, y = 0, buildings = 0, credits = 0, troops = 0;
    bool deployed = false, mobile = false;
};

void battle_rules();
bool starting_armies(int players);
Base base(bool enemy = false);
Base base_at(int seat);
bool deploy();     // Post a DEPLOY event to the player's mobile constructor.
int select_army(); // Select the player's combat units. Returns the count.
} // namespace ra2::factory
