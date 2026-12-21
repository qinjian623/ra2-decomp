// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "trial_naval.h"

namespace ra2::factory {
struct Base;
bool click_open_site(const Base& owner);
struct Harbor;
constexpr int harbor_deployment = 420;
bool move_yard(const Harbor* coast = nullptr);
bool crate_disk_state();
bool attack_survivor(int seat);
bool attack_keys(bool held);
bool attack_move_active();

struct CrateExercise {
    int stage = 0, x = 0, y = 0, initial = 0;
    bool input(bool network, bool host);
};

struct BaseExercise {
    int stage = 0;
    bool input(bool paused, int saved, const char *outcome);
    bool complete() const { return stage == 12; }
private:
    int exploration = 0, group_size = 0, opponent = 1, armies_seen = 0;
    bool explore(bool paused, int saved);
};

struct BaseFieldExercise {
    int stage = 0;
    bool input(bool paused, int saved, const char *outcome);
    bool complete() const { return stage == 10; }

private:
    LandingExercise landing_parties;
    bool ordered_ferry = false;
    int built = -1, initial_ore = 0, crossing_id = -1;
    bool mining = false, attack = false, crossed = false;
};
} // namespace ra2::factory
