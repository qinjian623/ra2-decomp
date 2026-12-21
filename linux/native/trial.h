// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include "../ddraw/display_modes.h"
#include "catalog.h"

namespace ra2::game {
// Keep the original 168-pixel sidebar usable and cap the 32-bit surface allocation.
constexpr bool trial_resolution(int width, int height)
{
    if (width < 800 || height < 600 || width > 2560 || height > 1440) return false;
    for (const auto& mode : ddraw::modes)
        if (mode[0] == width && mode[1] == height) return true;
    return false;
}

// The native trial initializes its own engine and plays in a temporary directory.
Entries trial_saves();
struct NetworkSave {
    std::string id, label, map; // The map name is for display, never a path to open.
    bool river = false;
};
std::vector<NetworkSave> network_saves(bool serial);
std::vector<NetworkSave> network_saves(std::istream& input, bool serial);
int launch_installed_campaign(const std::string& root, const std::string& id, bool resume);
int launch_trial(int count, const char* const* args, bool from_menu);
}
