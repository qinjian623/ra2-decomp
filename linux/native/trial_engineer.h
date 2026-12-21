// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::factory {
struct State;

struct EngineerSites {
    int health = 0;
    bool workshop = false, plant = false, lost = false;
    const char* hint(const State& s) const;
};

EngineerSites engineer_sites();
const char* bridge_order_hint();

// All three exercises issue the same factory and field orders.
constexpr int engineer_save = 520, engineer_end = 1020;
bool engineer_orders();
bool engineer_disk_state(bool battle = false);

constexpr int capture_save = 320;
bool capture_orders(int* network_ready = nullptr);
bool restore_power(bool finished);
bool relief(bool finished);
bool relief_disk();

struct EngineerExercise {
    int stage = 0;
    bool input(bool paused, int saved);
    bool complete() const { return stage == 7; }
};
}
