// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ra2::tiles { class TerrainCatalog; }

namespace ra2::game {
struct MapPoint {
    int x, y;
};
struct MapTile {
    MapPoint pos;
    int tile, subtile, height;
    bool local;
    int overlay = -1, overlay_data = 0;
};
struct MapObject {
    enum Kind { terrain, structure, smudge, unit, infantry, aircraft } kind;
    MapPoint pos;
    std::string type;
    int strength = 256;
    std::string owner;
    int facing = 0, subcell = 0; // Dir256 and StoppingCoordAbs index
    std::string mission;
    bool on_bridge = false;
    std::string owner_color; // Map override. Empty uses the house's rules entry.
};
struct Landscape {
    int width = 0, height = 0, base = 0, low = 0, high = 0;
    int local_x = 0, local_y = 0, local_width = 0, local_height = 0;
    int stored = 0, overlays = 0, ignored_waypoints = 0;
    std::string theater;
    // Only maps exported with the self-contained Linux generator use
    // these ranges. External maps take their tile IDs from their theater.
    bool generated = false;
    bool water(const MapTile& t) const { return generated && t.tile >= 1 && t.tile <= 14; }
    bool beach(const MapTile& t) const { return generated && t.tile >= 15 && t.tile <= 56; }
    std::vector<MapTile> tiles;
    std::vector<MapPoint> starts;
    std::vector<MapObject> objects;
    int ignored_objects = 0;
};

// Uses the original MapClass. Call only with no running game. A visitor
// may use the loaded MapClass until the temporary world is released.
Landscape load_landscape(const char* name, const std::function<void(const Landscape&)>& visit = {});
// In the same order as Landscape::tiles. A negative ramp means that the
// accompanying theater files did not describe that particular cell.
struct GroundTile {
    int land = -1, ramp = -1;
    unsigned char bridge = 0, lane = 0;
    bool broken() const { return bridge == 100 || bridge == 101; }
    unsigned char ore = 0; // 1..11 units, bit 4 for rich deposits
};
// Before mounting the game's archives, load any matching theater supplied
// alongside the selected map. If no cell matches, use the normal game files.
std::shared_ptr<tiles::TerrainCatalog> map_terrain(const Landscape& map, const std::string& path);
std::vector<GroundTile> load_ground(const Landscape& map, const std::string& path = {});
int check_map(const char* name);
int landscape_view(const char* name, bool self_test);
} // namespace ra2::game
