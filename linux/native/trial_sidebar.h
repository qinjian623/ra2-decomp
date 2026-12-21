// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::factory {
enum class Item;
bool select_icon_order(Item item, int& stage);
bool test_radar_tips(const char* left, const char* right);
bool test_icon_tip(int elapsed);

struct SentryExercise {
    int stage = 0, frame = 0, supply = 0, drain = 0, plants = 0;
    bool input(bool paused, int saved, bool engine, bool recording);
    bool complete() const { return stage == 14; }
};

struct SidebarExercise {
    int stage = 0;
    int preview = 0;
    bool input(bool recording);
    bool complete() const { return stage == 21; }
};
}
