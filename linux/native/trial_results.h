// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pixels.h"
#include <array>
#include <string>
#include <vector>

namespace ra2::trial {
class Results {
public:
    enum class Button { none, field, restart, leave };
    bool collect(int humans, bool restart, bool test,
                 const std::array<std::string, 8>* names = nullptr);
    void toggle() { visible = !visible; pressed = Button::none; }
    Button point(int x, int y) const;
    pixels::Color* draw(const char* outcome);
    bool available() const { return rows != 0; }
    bool visible = false;
    Button pressed = Button::none;
private:
    struct Player {
        int team, built, kills, lost, score, credits;
        bool local, ai, won;
        pixels::Color color;
        std::string name;
    };
    std::array<Player, 8> players{};
    std::vector<pixels::Color> screen;
    int rows = 0, seconds = 0, left = 0, top = 0, height = 0;
    bool can_restart = false;
};
} // namespace ra2::trial
