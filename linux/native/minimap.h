// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <SDL3/SDL.h>
#include <windows.h>
#include "pixels.h"

namespace ra2::game {
// The generated trials render their own panel. Project into the same pixel
// space as Tactical, so a click on high ground targets the displayed tile.
class Minimap {
    static constexpr int width = 152, height = 86;
    static int left();
    SDL_Rect toggle{104, 1, 58, 16};
    bool embedded = false;
    int top() const { return embedded ? 46 : 475; }
    std::array<pixels::Color, width * height> ground{};
    SDL_Rect world{}, image{};
    SDL_Point target{};
    bool open = false, pending = false, dragging = false;
    bool eat_left = false, eat_right = false;
    int last_frame = -1;
    SDL_Point project(int x, int y) const;
    void terrain();
    void show(bool value);
public:
    void sidebar(bool enabled);
    bool receive(const MSG& message);
    bool move_camera();
    bool visible() const { return open; }
    void draw(pixels::Canvas panel, const char* status = nullptr);
    void reset();
#ifdef RA2_TEST_MINIMAP
    bool exercise(pixels::Canvas panel, bool (*redraw)());
#endif
};
} // namespace ra2::game
