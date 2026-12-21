// SPDX-License-Identifier: GPL-3.0-or-later
// Read an external map in its own process. Transfer geometry, ground
// properties and optional local tile references. Never transmit artwork.
#include "landscape.h"
#include "game_directory.h"
#include <algorithm>
#include <utility>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "ramp.hh"
#include "overlay.hh"
#include "xpipe.h"

namespace {
using ra2::game::Landscape;

// No original TMP files are required. Infer slopes at single-level steps.
// RAMP_WEST descends west, so its higher neighbor is one cell to the east.
RampType slope(const Cell& pos)
{
    struct Step { int dx, dy; RampType ramp; };
    static constexpr Step directions[] = {
        {1,0,RAMP_WEST}, {0,1,RAMP_NORTH}, {-1,0,RAMP_EAST}, {0,-1,RAMP_SOUTH},
        {1,1,RAMP_CORNER_NW}, {-1,1,RAMP_CORNER_NE}, {-1,-1,RAMP_CORNER_SE}, {1,-1,RAMP_CORNER_SW}
    };
    for (auto step : directions) {
        Cell next(pos.X + step.dx, pos.Y + step.dy);
        if (Map.In_Radar(next) && Map.Is_Valid(next) && Map[next].Height == Map[pos].Height + 1)
            return step.ramp;
    }
    return RAMP_NONE;
}

// Preserve the ground classification, without transferring any TMP pixels.
// These are the inverse of IsometricTileTypeClass::Land_Type's 16 entries.
// The trial has no tunnel connections, so closed entrances block vehicles.
int material(int land)
{
    switch (land) {
    case LAND_ICE: return 1;
    case LAND_RAILROAD: return 6;
    case LAND_TUNNEL: case LAND_ROCK: return 7;
    case LAND_WATER: return 9;
    case LAND_BEACH: return 10;
    case LAND_ROAD: return 11;
    case LAND_ROUGH: return 14;
    default: return 0;
    }
}

// Translate only recognized placements. Never copy a map's object names,
// owner names or rule changes into the generated INI files.
int civilian(const ra2::game::MapObject& object)
{
    using ra2::game::MapObject;
    const auto upper = [](std::string name) {
        for (char& c : name)
            if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        return name;
    };
    const auto name = upper(object.type);
    if (object.kind == MapObject::terrain)
        return name.rfind("TREE", 0) == 0 || name.rfind("TIBTRE", 0) == 0;
    if (object.kind != MapObject::structure || upper(object.owner) != "NEUTRAL" || !object.strength)
        return 0;
    // Optional neutral sites. Tags 3..5 follow mission_technology.SITES.
    if (name == "CAOILD") return 3;
    if (name == "CATHOSP") return 4;
    if (name == "CAMACH") return 5;
    if (name == "CABHUT") return 6;
    // Represent homes, farmhouses and city blocks with a trial shelter.
    // Keep special facilities, lights and street decoration out of combat.
    for (const char *prefix : {"CAHSE", "CAEUR", "CAFRM", "CAFARM", "CABARN", "CABUNK",
                               "CANEWY", "CANWY", "CAMIAM", "CACHIG", "CASEAT", "CAWASH",
                               "CAPARS", "CATEXS", "CAMEX", "CARUS", "CAURB", "CASANF"})
        if (name.rfind(prefix, 0) == 0) return 2;
    return 0;
}

void export_field(const Landscape& map, bool shared_tiles, const char* game_dir)
{
    if (map.low < 0 || map.high > 14 || map.base > 14) throw std::runtime_error("unsupported map elevation");
    auto ground = ra2::game::load_ground(map);
    bool from_game = false;
    // This one-shot reader has already loaded the selected map. Try the
    // installation's theater only if the map folder supplied no matching
    // cells. Combining catalogs would give the same tile ID two meanings.
    if (!map.generated && game_dir &&
        std::none_of(ground.begin(), ground.end(), [](auto& cell) { return cell.ramp >= 0; }) &&
        ra2::platform::set_game_directory(game_dir)) {
        ground = ra2::game::load_ground(map);
        from_game = true;
    }
    int known = 0;
    // Indices 0..29 are the original trial's three shades of clear ground,
    // roads and inferred steps. Append only the real materials used here.
    std::vector<std::pair<int,int>> extra;
    if (shared_tiles) {
        // One campaign loads a single TemperatMD.ini. Keep IDs for each
        // surface and slope (and the bridge heads after them) identical
        // even if the first map is all land and the second starts at sea.
        // The lake on the built-in field uses 30, flat water.
        for (int land : {9, 1, 6, 7, 10, 11, 14, 0})
            for (int ramp = land ? 0 : RAMP_CORNER_SW + 1; ramp < RAMP_COUNT; ++ramp)
                extra.emplace_back(land, ramp);
    }
    std::vector<unsigned char> sites;
    sites.reserve(map.tiles.size() * 10);
    for (std::size_t i = 0; i < map.tiles.size(); ++i) {
        const auto& tile = map.tiles[i];
        Cell pos(tile.pos.x, tile.pos.y);
        auto& c = Map[pos];
        const bool described = ground[i].ramp >= 0;
        // The generator defines land and water without shipping any TMPs.
        if (described && !map.generated) ++known;
        int ramp = described ? ground[i].ramp : int(slope(pos));
        // OverlayClass::Mark cannot place resources on corner slopes. If
        // this is just an inferred diagonal, trust the map's deposit.
        if (!described && ground[i].ore && ramp > RAMP_SOUTH) ramp = RAMP_NONE;
        const auto& cell = ground[i];
        if (cell.bridge && !described) ramp = RAMP_NONE;
        // A high span leaves the ground layer available to pass underneath.
        const bool low = cell.bridge >= OVERLAY_LOWBRIDGE_FIRST && cell.bridge <= OVERLAY_LOWBRIDGE_LAST;
        const int surface = low && !described ? 9 : material(cell.land);
        int type = 10 * (tile.height % 3) + (ramp ? 1 + ramp : int(!described && tile.tile > 0));
        if (surface || ramp > RAMP_CORNER_SW) {
            const auto index = std::make_pair(surface,ramp);
            auto entry = std::find(extra.begin(),extra.end(),index);
            type = 30 + int(entry-extra.begin());
            if (entry == extra.end()) {
                if (shared_tiles) throw std::runtime_error("unknown campaign terrain type");
                extra.push_back(index);
            }
        }
        c.ITType = static_cast<IsometricTileType>(type);
        // The two neighbors at the back of the diamond can both be
        // higher. Each level leaves a 15-pixel wall above the low tile.
        auto rise = [&](const Cell& next) {
            if (!Map.In_Radar(next) || !Map.Is_Valid(next)) return 0;
            const int delta = int(Map[next].Height) - tile.height;
            return delta > 0 ? delta : 0;
        };
        c.SubTile = rise(Cell(pos.X - 1, pos.Y)) + 15 * rise(Cell(pos.X, pos.Y - 1));
        c.IsIceGrowthAllowed = false;
        // The engine reserves PASSABLE_BEACH for amphibious units and
        // water-beach movement. Keep normal troops on the land side.
        const bool passable = low ? !cell.broken() : surface != 7 && surface != 9 && surface != 10;
        const bool foundation = !cell.bridge && !ramp && (!surface || surface == 11);
        const int flags = int(tile.local) | (foundation ? 2 : 0) | (passable ? 4 : 0) | (type << 3);
        for (int value : {int(pos.X), int(pos.X) >> 8, int(pos.Y), int(pos.Y) >> 8, tile.height,
                          flags, flags >> 8, int(cell.ore), int(cell.bridge), int(cell.lane)})
            sites.push_back(static_cast<unsigned char>(value));
    }

    // MapClass::Compute_Zone_Connections identifies both ends by their
    // BridgeSet indices and sub-tiles. Two roads can share a middle pier.
    const int banks = 30 + int(extra.size());
    struct Entry { std::size_t span; Cell bank; int first; bool vertical; };
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < map.tiles.size(); ++i) {
        const auto span = ground[i].bridge;
        const bool wood = span == OVERLAY_BRIDGEHEAD21 || span == OVERLAY_BRIDGEHEAD22;
        if (!wood && span != OVERLAY_BRIDGE1 && span != OVERLAY_BRIDGE2) continue;
        // The generated theater reserves 16 tiles for ordinary high
        // bridges, then a distinct WoodBridgeSet with the same layout.
        const int first = banks + (wood ? 16 : 0);
        const auto& tile = map.tiles[i];
        const bool vertical = span == OVERLAY_BRIDGE2 || span == OVERLAY_BRIDGEHEAD22;
        const int head = vertical ? 3 : 0;
        for (int delta : {-1, 1}) {
            Cell pos(tile.pos.x + (vertical ? 0 : delta), tile.pos.y + (vertical ? delta : 0));
            if (!Map.In_Radar(pos) || !Map.Is_Valid(pos)) continue;
            auto& bank = Map[pos];
            if (bank.Height != tile.height + BRIDGE_CELL_HEIGHT) continue;
            const bool middle = bank.ITType == first + head + (delta < 0 ? 2 : 0);
            const int index = middle ? (vertical ? 11 : 6) : head + (delta > 0 ? 2 : 0);
            bank.ITType = static_cast<IsometricTileType>(first + index);
            bank.SubTile = !middle && delta < 0 ? 7 : (vertical ? 2 : 4);
            if (delta < 0) entries.push_back({i, pos, first, vertical});
        }
    }

    // A cell becomes a pier only after both spans have been seen. Do not
    // depend on the order of the map's packed tile records.
    for (const auto& [i, pos, first, vertical] : entries) {
        const auto& bank = Map[pos];
        if (bank.ITType == first + (vertical ? 11 : 6)) {
            // Set_Bridge_Middle_State lowers adjacent cells of the same
            // type. Repair raises all three lanes. Leave the valley's own
            // ground type under the next deck: a new approach there would
            // stop a repair from the far bank before it reaches this pier.
            for (int lane : {-1, 1}) {
                const Cell p(pos.X + (vertical ? lane : 0), pos.Y + (vertical ? 0 : lane));
                if (!Map.In_Radar(p) || !Map.Is_Valid(p)) continue;
                auto& side = Map[p];
                const int type = side.ITType;
                if (side.Height != bank.Height || type < 0 || type >= banks) continue;
                // Only use level clear ground and road, not a crossing,
                // sloping approach or water at some other elevation.
                if (type < 30 ? type % 10 > 1 : extra[type - 30] != std::make_pair(11, 0)) continue;
                side.ITType = bank.ITType;
                side.SubTile = vertical ? 2 + lane : 4 + 2 * lane;
            }
            continue;
        }
        // Only the first span has a west/north approach. Its synthetic
        // foot tiles preserve land or water and the four-level bank wall.
        const int head = vertical ? 3 : 0;
        const int land = material(ground[i].land);
        if (bank.ITType == first + head && (land == 0 || land == 9) && ground[i].ramp <= RAMP_NONE) {
            const auto& tile = map.tiles[i];
            auto& foot = Map[Cell(tile.pos.x, tile.pos.y)];
            foot.ITType = static_cast<IsometricTileType>(first + head + (land == 9));
            foot.SubTile = vertical ? 12 : 8;
        }
    }

    // DisplayClass::Read_INI uses a 640 x 400 x 2 byte staging surface.
    // One extra byte detects overflow even if BufferPipe truncates its input.
    std::vector<unsigned char> packed(640 * 400 * 2 + 1);
    BufferPipe output(packed.data(), static_cast<int>(packed.size()));
    int length = Map.Write_Binary_5(output);
    if (length <= 0 || static_cast<unsigned>(length) >= packed.size())
        throw std::runtime_error("generated terrain exceeds the engine's map buffer");
    std::printf("%d %d %d %d %d %d %d %zu\n", map.width, map.height, map.base, map.local_x,
                map.local_y, map.local_width, map.local_height, map.starts.size());
    for (auto p : map.starts) {
        Cell pos(p.x, p.y);
        std::printf("%d %d %d\n", p.x, p.y, Map.In_Local_Radar(pos, false));
    }
    std::printf("%zu %d %zu %d\n", map.tiles.size(), known, extra.size(), int(from_game));
    for (const auto& [kind,ramp] : extra) std::printf("%d %d\n",kind,ramp);
    std::vector<std::pair<int,const ra2::game::MapObject*>> objects;
    for (const auto& object : map.objects)
        if (int kind = civilian(object)) objects.emplace_back(kind, &object);
    std::printf("%zu\n", objects.size());
    for (const auto& [kind, object] : objects) {
        // An unsupported art name must not remove an otherwise valid placement.
        const auto& stem = object->type;
        const bool valid = kind <= 2 && !stem.empty() && stem.size() <= 24 &&
            stem.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
        std::printf("%d %d %d %d %s\n", kind, object->pos.x, object->pos.y, object->strength,
                    valid ? stem.c_str() : "");
    }
    // Map.Write_Binary_5 above used the trial's stable terrain IDs. Keep
    // artwork separate so it cannot affect a replay or the IPX game state.
    // Trees and shelters can have local art even when no TMP tiles matched.
    std::printf("%s\n", map.theater.c_str());
    if (known) {
        for (std::size_t i = 0; i < map.tiles.size(); ++i) {
            const auto& tile = map.tiles[i];
            if (ground[i].ramp >= 0)
                std::printf("%d %d %d %d\n", tile.pos.x, tile.pos.y, tile.tile, tile.subtile);
        }
    }
    if (std::fwrite(sites.data(), 1, sites.size(), stdout) != sites.size())
        throw std::runtime_error("could not write construction sites");
    if (std::fwrite(packed.data(), 1, length, stdout) != static_cast<unsigned>(length))
        throw std::runtime_error("could not write skirmish map");
}
} // namespace

int inspect_skirmish_map(const char* name, bool mission, bool shared_tiles, const char* game_dir)
try {
    ra2::game::load_landscape(name, [=](const Landscape& map) {
        if (!mission && map.starts.size() < 2)
            throw std::runtime_error("a skirmish needs at least two starting points");
        export_field(map, shared_tiles, game_dir);
    });
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "ra2: skirmish map: %s\n", e.what());
    return 1;
}
