// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace ra2::game {
// The menu keeps exported maps in the user's data directory. The game
// directory can be mounted read-only and is never used as a scratch area.
struct MapGenerator {
    enum class Terrain { land, lake, islands };
    enum class Size { Small, Medium, Large, Huge };
    static constexpr int button = 17220, terrain_box = 17225, size_box = 17227, ore_box = 17228;
    int players = 2;
    Terrain terrain = Terrain::land;
    Size size = Size::Small;
    std::string seed, ore_density = "40";
    bool populate(HWND window) const;
    void read(HWND window);
    // Resolve the seed and output name without touching the user's files.
    const char* export_options(std::string& name, std::vector<std::string>& flags) const;
    const char* request(std::string& map, std::vector<std::string>& args) const;
};
std::string generated_map_directory();
} // namespace ra2::game
