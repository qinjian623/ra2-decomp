// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::factory {
bool launch_test_boat();
constexpr int fleet_save = 310, crossing_save = 1130;
bool landing_battle();
bool launch_test_fleet();
bool fleet_disk_state(bool channel);
bool on_island(int x, int y);
bool naval_combat_complete();

struct FleetExercise {
    int stage = 0;
    bool input(bool paused, int saved, bool engine_sidebar, bool coastal);
    bool complete() const { return stage == 14; }
    bool watch_landing(int seat);
    bool boarded() const { return passenger >= 0; }
private:
    int x = 0, y = 0, z = 0;
    enum class Landing { off, boarding, crossing, unloading, attacking, hit };
    Landing landing = Landing::off;
    int carrier = -1, passenger = -1, target = -1, strength = 0;
    void observe_landing(int seat = 1);
};

struct LandingExercise {
    FleetExercise fleets[7];
    bool attack(int first);
};

struct NavalExercise {
    int stage = 0;
    bool input(bool paused, int saved, bool engine_sidebar);
    bool complete() const { return stage == 36; }
private:
    int x = 0, y = 0;
    bool attacked = false, sinking = false;
};
}
