// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include "file_path.h"
#include "game_directory.h"
#include "landscape.h"
#include "game_archive.h"
#include "land.hh"
#include "overlay.hh"
#include "ramp.hh"
#include "../map/tiles/tiles.h"

namespace ra2::game {
// The trial uses two generated resources. Only pass their positions and
// amounts, never an unverified overlay index to the engine's OverlayTypes.
static_assert(OVERLAY_BRIDGE1 == 24 && OVERLAY_BRIDGE2 == 25);
static_assert(OVERLAY_BRIDGEHEAD21 == 237 && OVERLAY_BRIDGEHEAD22 == 238);
static_assert(OVERLAY_LOWBRIDGE_01 == 74 && OVERLAY_LOWBRIDGE_27 == 100);
static unsigned char deposit(const MapTile& tile)
{
    const int id = tile.overlay, amount = tile.overlay_data;
    if (!tile.local || amount < 1 || amount > 11) return 0;
    if ((id >= OVERLAY_LARGE_TIBERIUM01 && id <= OVERLAY_LARGE_TIBERIUM12) ||
        (id >= OVERLAY_GEMS1 && id <= OVERLAY_GEMS4)) return 16 + amount;
    if (id >= OVERLAY_GOLD1 && id <= OVERLAY_GOLD4) return amount;
    for (int base : {OVERLAY_TIBERIUM01, OVERLAY_TIBERIUM2_01, OVERLAY_TIBERIUM3_01})
        if (id >= base && id < base + 20) return amount;
    return 0;
}

static void mount_terrain(Packages& packages, const Landscape& map)
{
    packages.mount_core();
    for (const auto& name : tiles::theater_archives(map.theater.c_str()))
        packages.optional(name.c_str());
}

std::shared_ptr<tiles::TerrainCatalog> map_terrain(const Landscape& map, const std::string& path)
{
    if (map.generated || map.theater.empty() || path.empty()) return {};
    // The outer archive, not its ZIP/YRO members, determines the folder.
    namespace fs = std::filesystem;
    const auto parent = fs::path(path.substr(0, path.find(':'))).parent_path();
    if (parent.empty()) return {};
    // read_map accepts a different case for the local directory as well.
    const auto folder = files::selected_spelling(parent.string());
    const auto previous = files::game_root();
    std::error_code ec;
    if (previous.empty() || fs::equivalent(folder, previous, ec) ||
        !platform::set_game_directory(folder.c_str())) return {};

    std::shared_ptr<tiles::TerrainCatalog> local;
    try {
        Packages packages;
        mount_terrain(packages, map);
        auto source = std::make_shared<tiles::TerrainCatalog>(map.theater.c_str());
        if (source->valid()) {
            // Resolve every referenced tile before closing the local MIX files.
            // Objects, sound and user settings still belong to the installation.
            bool matched = false;
            for (const auto& t : map.tiles)
                if (source->lookup(t.tile, t.subtile)) matched = true;
            if (matched) {
                source->freeze();
                local = std::move(source);
            }
        }
    } catch (...) {
        platform::set_game_directory(previous.c_str());
        throw;
    }
    if (!platform::set_game_directory(previous.c_str()))
        throw std::runtime_error("cannot return to game directory");
    if (local) std::puts("ra2: using terrain from map directory");
    return local;
}

std::vector<GroundTile> load_ground(const Landscape& map, const std::string& path)
{
    std::vector<GroundTile> ground(map.tiles.size());
    if (map.theater.empty()) return ground;
    Packages packages;
    auto catalog = map_terrain(map, path);
    if (!map.generated && !catalog) {
        mount_terrain(packages, map);
        catalog = std::make_shared<tiles::TerrainCatalog>(map.theater.c_str());
    }
    for (std::size_t i = 0; i < map.tiles.size(); ++i) {
        const auto& tile = map.tiles[i];
        auto& cell = ground[i];
        if (map.generated) {
            cell = {map.water(tile) ? LAND_WATER : map.beach(tile) ? LAND_BEACH : LAND_CLEAR, RAMP_NONE};
        } else if (catalog->valid()) {
            if (auto item = catalog->lookup(tile.tile, tile.subtile)) cell = {item->land, item->ramp};
        }
        // Both low bridge sets use the same 28 states and three lanes.
        // Exclude malformed frame numbers before passing data to SHP drawing.
        int span = tile.overlay;
        if (span >= OVERLAY_LOWBRIDGE2_01 && span < OVERLAY_LOWBRIDGE2_FAKE_END1)
            span += OVERLAY_LOWBRIDGE_01 - OVERLAY_LOWBRIDGE2_01;
        if (span >= OVERLAY_LOWBRIDGE_FIRST && span <= OVERLAY_LOWBRIDGE_LAST &&
            tile.overlay_data >= 0 && tile.overlay_data < 3 && cell.ramp <= RAMP_SOUTH) {
            cell.bridge = span;
            cell.lane = tile.overlay_data;
        }
        // A high bridge has one overlay per cross-section, not per lane.
        // The original engine expands it to the neighboring cells.
        if (tile.local && cell.ramp <= RAMP_SOUTH &&
            (((span == OVERLAY_BRIDGE1 || span == OVERLAY_BRIDGEHEAD21) &&
              tile.overlay_data >= OVERLAYDATA_BRIDGE_EW_FULL1 &&
              tile.overlay_data <= OVERLAYDATA_BRIDGE_EW_END2) ||
             ((span == OVERLAY_BRIDGE2 || span == OVERLAY_BRIDGEHEAD22) &&
              tile.overlay_data >= OVERLAYDATA_BRIDGE_NS_FULL1 &&
              tile.overlay_data <= OVERLAYDATA_BRIDGE_NS_END2))) {
            cell.bridge = span;
            cell.lane = tile.overlay_data;
        }
        if (cell.ramp <= RAMP_SOUTH && cell.land != LAND_WATER && cell.land != LAND_BEACH &&
            cell.land != LAND_TUNNEL && cell.land != LAND_ROCK)
            cell.ore = deposit(tile);
    }
    return ground;
}
} // namespace ra2::game
