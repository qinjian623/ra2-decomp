// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pixels.h"
#include <windows.h>
#include <array>
#include <cstdint>
#include <vector>

namespace ra2::game {
// These are the files looked up by the game's menu code in txtlabel2.cpp.
// A MIX index is keyed by ID, so listing it does not yield the file names.
struct InterfaceImage {
    const char* name;
    const char* palette;
    int menu_width = 0;
};
inline constexpr InterfaceImage interface_images[] = {
    {"MNSCRNL.SHP","SHELL.PAL",800}, {"MNSCRNS.SHP","SHELL.PAL",640},
    {"MNBTTN.SHP","MAINBTTN.PAL"}, {"SDBTNANM.SHP","SDBTNANM.PAL"},
    {"SDTP.SHP","SHELL.PAL"}, {"SDMPBTN.SHP","SHELL.PAL"},
    {"SDBTNBKGD.SHP","SHELL2.PAL"}, {"SDBTM.SHP","SHELL.PAL"},
    {"LWSCRNL.SHP","SHELL.PAL"}, {"LWSCRNS.SHP","SHELL.PAL"},
    {"GLSLMD.SHP","GLSMD.PAL"}, {"GLSSMD.SHP","GLSMD.PAL"},
};

using GameColors = std::array<pixels::Color,256>;
GameColors palette_colors(const std::vector<std::uint8_t>& bytes);
bool draw_menu_background(pixels::Canvas canvas, bool report);
void install_menu_buttons(HWND dialog, bool report);
} // namespace ra2::game
