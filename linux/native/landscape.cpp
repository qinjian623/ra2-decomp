// SPDX-License-Identifier: GPL-3.0-or-later
#include "landscape.h"
#include "game_archive.h"
#include "map_pack.h"
#include "overlay_pack.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "cell.h"
#include "ccini.h"
#include "rules.h"
#include "scenario.h"
#include "xstraw.h"

namespace ra2::game {
namespace {
using Text = std::string_view;
using Error = std::invalid_argument;

Text trim(Text line)
{
    const auto begin = line.find_first_not_of(" \t");
    if (begin == Text::npos) return {};
    return line.substr(begin, line.find_last_not_of(" \t") - begin + 1);
}

std::string house_key(Text name)
{
    std::string result(name);
    for (auto& c : result) c = std::toupper(static_cast<unsigned char>(c));
    return result;
}

int number(Text field)
{
    int value = 0;
    field = trim(field);
    if (!field.empty()) {
        const auto end = field.data() + field.size();
        auto result = std::from_chars(field.data(), end, value);
        if (result.ec == std::errc() && result.ptr == end) return value;
    }
    throw Error("invalid map number");
}

// INIClass uses fixed-size buffers for coordinates and Get_UUBlock lines.
// Only pass bounded data for this map inspection to the original parser.
struct Sections {
    struct Pack {
        const char* name;
        std::string encoded{};
        int row = 0;
        void append(Text key, Text value)
        {
            if (number(key) != ++row || value.empty()) throw Error(std::string("unordered rows in ") + name);
            if (value.size() > 8 * 1024 * 1024 - encoded.size()) throw Error(std::string(name) + " too large");
            encoded.append(value);
        }

        Bytes overlays() const
        {
            Bytes cells;
            if (row && !decode_overlay_pack(decode_map_section(encoded, name), cells))
                throw Error(std::string("invalid ") + name);
            return cells;
        }
    };
    std::string text;
    int ignored = 0;
    int ignored_objects = 0;
    std::vector<MapObject> objects;
    std::unordered_map<std::string,std::string> owner_colors;
    Pack terrain{"IsoMapPack5"}, overlay{"OverlayPack"}, overlay_data{"OverlayDataPack"};

    // Record the placements without creating gameplay objects in the
    // temporary map. Their owners and missions belong to the next world.
    void object(MapObject::Kind kind, Text key, Text value)
    {
        auto field = [&]() {
            auto comma = value.find(',');
            auto result = trim(value.substr(0,comma));
            value.remove_prefix(comma == Text::npos ? value.size() : comma + 1);
            return result;
        };
        MapObject item{kind,{},{}};
        const bool owned = kind != MapObject::terrain && kind != MapObject::smudge;
        if (owned) item.owner = field();
        auto name = field();
        if (name.empty() || name.size() > 24 || name.find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != Text::npos)
            throw Error("invalid object type");
        item.type = name;
        if (kind == MapObject::terrain) {
            const int cell = number(key);
            item.pos = {cell % 1000, cell / 1000};
        } else {
            if (owned) item.strength = std::clamp(number(field()),0,256);
            item.pos = {number(field()), number(field())};
            if (kind == MapObject::smudge && !value.empty() && number(field()) != 0) return;
            if (kind == MapObject::infantry) {
                item.subcell = number(field());
                if (item.subcell < 0 || item.subcell >= int(ARRAY_SIZE(StoppingCoordAbs)))
                    throw Error("invalid infantry position");
                item.mission = field();
            }
            if (owned && !value.empty()) item.facing = number(field()) & 255;
            if (kind == MapObject::unit || kind == MapObject::aircraft) item.mission = field();
            if (kind == MapObject::unit || kind == MapObject::infantry) {
                field(); // trigger tag
                field(); // veterancy
                field(); // group
                auto bridge = field();
                if (!bridge.empty()) item.on_bridge = number(bridge) != 0;
            }
        }
        if (item.pos.x < 0 || item.pos.x >= MAP_CELL_W || item.pos.y < 0 || item.pos.y >= MAP_CELL_H)
            throw Error("object outside cell array");
        objects.push_back(std::move(item));
    }

    explicit Sections(const Bytes& bytes)
    {
        Text data(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (data.substr(0, 3) == "\xef\xbb\xbf") data.remove_prefix(3);
        enum { skip, metadata, points, pack, placement } state = skip;
        auto kind = MapObject::terrain;
        Pack* current = nullptr;
        Text section;
        while (!data.empty()) {
            const auto end = data.find_first_of("\r\n");
            auto line = data.substr(0, end);
            data.remove_prefix(end == Text::npos ? data.size() : end + 1);
            line = trim(line.substr(0, line.find(';')));
            if (line.empty()) continue;
            if (line.front() == '[') {
                section = line;
                auto equals = [line](const char* name) {
                    return line.size() == std::strlen(name) && !strncasecmp(line.data(), name, line.size());
                };
                if (equals("[IsoMapPack5]")) current = &terrain;
                else if (equals("[OverlayPack]")) current = &overlay;
                else if (equals("[OverlayDataPack]")) current = &overlay_data;
                else current = nullptr;
                if (current) { state = pack; continue; }
                static constexpr struct { const char* name; MapObject::Kind kind; } placements[] = {
                    {"[Terrain]", MapObject::terrain}, {"[Structures]", MapObject::structure},
                    {"[Smudge]", MapObject::smudge}, {"[Units]", MapObject::unit},
                    {"[Infantry]", MapObject::infantry}, {"[Aircraft]", MapObject::aircraft}
                };
                state = skip;
                for (auto section : placements) {
                    if (equals(section.name)) {
                        kind = section.kind;
                        state = placement;
                        break;
                    }
                }
                if (state == placement) continue;
                if (equals("[Map]") || equals("[Header]")) state = metadata;
                else if (equals("[Waypoints]")) state = points;
                else state = skip;
                if (state != skip) text.append(line).append("\r\n");
                continue;
            }
            const auto sep = line.find('=');
            if (state == skip) {
                // House sections may follow their placements. House names
                // are matched case-insensitively by HouseClass.
                if (sep == Text::npos || section.size() < 3 || section.size() > 33 ||
                    section.back() != ']' || section.find('\0') != Text::npos ||
                    line.size() > 64 || line.find('\0') != Text::npos) continue;
                const auto key = trim(line.substr(0,sep));
                if (key.size() == 5 && !strncasecmp(key.data(),"Color",5)) {
                    if (owner_colors.size() >= 4096) throw Error("too many map colors");
                    auto color = trim(line.substr(sep+1));
                    if (color.size() <= 31) owner_colors[house_key(section.substr(1,section.size()-2))] = color;
                }
                continue;
            }
            if (state == placement) {
                if (objects.size() >= MAP_CELL_TOTAL) throw Error("too many map objects");
                if (sep == Text::npos || line.size() > 1024 || line.find('\0') != Text::npos) {
                    ++ignored_objects;
                    continue;
                }
                try {
                    object(kind,line.substr(0,sep),line.substr(sep+1));
                } catch (const Error&) {
                    ++ignored_objects;
                }
                continue;
            }
            if (sep == Text::npos || line.find('\0') != Text::npos) throw Error("bad map entry");
            const auto key = trim(line.substr(0, sep));
            const auto value = trim(line.substr(sep + 1));
            if (state == pack) {
                current->append(key, value);
            } else {
                if (line.size() > 512 || text.size() > 256 * 1024) throw Error("map metadata too large");
                if (state == points) {
                    int index = number(key);
                    if (index < 0 || index >= WAYPT_COUNT) continue;
                    const auto pos = number(value);
                    if (pos < 0 || pos % 1000 >= MAP_CELL_W || pos / 1000 >= MAP_CELL_H) {
                        // Some original maps contain editor waypoints outside the
                        // grid (Lostlake.mmx). Never index the map at those cells.
                        if (index < 8) throw Error("player waypoint outside cell array");
                        ++ignored;
                        continue;
                    }
                }
                text.append(line).append("\r\n");
            }
        }
    }
};

struct World {
    RulesClass rules;
    ScenarioClass scenario;
    World()
    {
        Rule = &rules;
        Scen = &scenario;
        Map.MapClass::One_Time();
    }
    ~World()
    {
        Map.Free_Cells();
        Map.Shutdown();
        Map.Array.Clear();
        Rule = nullptr;
        Scen = nullptr;
    }
};

void read_tiles(const MapPack& block, Landscape& map)
{
    // A cell ID, tile number, subtile, level and ice flag. The stream ends
    // with the four bytes of CELL_NONE, even for an entirely flat map.
    constexpr std::size_t record = 11;
    static_assert(sizeof(Cell) == 4 && sizeof(CellClass::ITType) == 4);
    const auto& data = block.plain;
    if (data.size() < 4 || (data.size() - 4) % record ||
        std::memcmp(data.data() + data.size() - 4, "\0\0\0\0", 4) != 0)
        throw Error("incomplete IsoMapPack5 terrain");
    std::vector<bool> seen(MAP_CELL_TOTAL);
    auto position = [](const std::uint8_t* p) { return Cell(p[0] + p[1]*256, p[2] + p[3]*256); };
    map.stored = static_cast<int>((data.size() - 4) / record);
    for (std::size_t i = 0; i < data.size() - 4; i += record) {
        const auto point = position(data.data() + i);
        if (!Map.In_Radar(point) || !Map.Is_Valid(point)) throw Error("tile outside playable map");
        const int at = point.X + point.Y * MAP_CELL_W;
        if (seen[at]) throw Error("duplicate cell in IsoMapPack5");
        seen[at] = true;
    }
    BufferStraw straw(block.packed.data(), static_cast<int>(block.packed.size()));
    if (!Map.Read_Binary_5(straw)) throw Error("MapClass failed to load tiles");
    for (std::size_t i = 0; i < data.size() - 4; i += record) {
        const auto* p = data.data() + i;
        const auto& cell = Map[position(p)];
        int tile;
        std::memcpy(&tile, p + 4, 4);
        if (static_cast<int>(cell.ITType) != tile || cell.SubTile != p[8] ||
            static_cast<unsigned char>(cell.Height) != p[9] || cell.IsIceGrowthAllowed != p[10])
            throw Error("original engine read different tile data");
    }
}

void read_starts(CCINIClass& ini, Landscape& map)
{
    int count = ini.Get_Int("Header", "NumberStartingPoints", -1);
    if (count < -1 || count > int(ARRAY_SIZE(Scen->StartingPoints)))
        throw Error("invalid number of player starts");
    if (count >= 0 && !Scen->ReadStartPoints(ini)) throw Error("bad player start header");
    Scen->Read_Waypoints(ini);
    for (int i = 0; i < (count < 0 ? 8 : count); ++i) {
        Cell pos = Scen->Get_Waypoint_Cell(i);
        if (pos == CELL_NONE && count < 0) break;
        if (pos == CELL_NONE) {
            auto p = Scen->StartingPoints[i];
            if (p.X < 0 || p.X >= MAP_CELL_W || p.Y < 0 || p.Y >= MAP_CELL_H)
                throw Error("bad starting point in header");
            pos = Cell(p.X, p.Y);
        }
        if (!Map.In_Radar(pos)) throw Error("starting point outside map");
        map.starts.push_back({pos.X, pos.Y});
    }
}
} // namespace

Landscape load_landscape(const char* name, const std::function<void(const Landscape&)>& visit)
{
    if (Rule || Scen || Map.Array.Length() || GameActive)
        throw std::logic_error("the game map is already in use");
    auto data = read_map(name);
    if (data.empty()) throw Error("empty map");
    Sections sections(data);
    CCINIClass ini;
    BufferStraw input(sections.text.data(), static_cast<int>(sections.text.size()));
    if (!ini.Load(input, false)) throw Error("CCINIClass failed to load map");
    const Rect empty(0,0,0,0);
    const auto size = ini.Get_Rect("Map", "Size", empty);
    const auto local = ini.Get_Rect("Map", "LocalSize", size);
    if (size.X || size.Y || size.Width < 5 || size.Height < 9 ||
        size.Width >= MAP_CELL_W || size.Height >= MAP_CELL_H || size.Width + size.Height > MAP_CELL_W)
        throw Error("invalid Map Size");
    if (local.X < 0 || local.Y < 0 || local.Width <= 0 || local.Height <= 0 ||
        local.Width > size.Width - local.X || local.Height > size.Height - local.Y)
        throw Error("invalid Map LocalSize");
    Landscape map;
    map.ignored_waypoints = sections.ignored;
    map.generated = ini.Get_Int("Map", "TrialTileSet", 0) == 1;
    map.width = size.Width;
    map.height = size.Height;
    map.local_x = local.X;
    map.local_y = local.Y;
    map.local_width = local.Width;
    map.local_height = local.Height;
    map.base = ini.Get_Int("Map", "Level", 0);
    if (map.base < 0 || map.base > 127) throw Error("invalid base level");
    char theater[48]{};
    ini.Get_String("Map", "Theater", "TEMPERATE", theater, sizeof(theater));
    if (!*theater || std::strspn(theater, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::strlen(theater))
        throw Error("invalid theater name");
    map.theater = theater;
    const int expected = (2 * map.width - 1) * map.height;
    const auto block = read_map_pack(sections.terrain.encoded, expected * 11 + 4, "IsoMapPack5");
    const auto overlays = sections.overlay.overlays();
    const auto details = sections.overlay_data.overlays();
    if (overlays.empty() && !details.empty()) throw Error("OverlayDataPack without OverlayPack");
    World world;
    Map.MapClass::Set_Map_Dimensions(size, true, map.base, false);
    Map.MapClass::Set_Local_Dimensions(local);
    read_tiles(block, map);
    read_starts(ini, map);
    map.ignored_objects = sections.ignored_objects;
    for (auto& object : sections.objects) {
        Cell pos(object.pos.x,object.pos.y);
        if (!Map.In_Radar(pos) || !Map.Is_Valid(pos)) {
            ++map.ignored_objects;
            continue;
        }
        if (!object.owner.empty()) {
            auto color = sections.owner_colors.find(house_key(object.owner));
            if (color != sections.owner_colors.end()) object.owner_color = color->second;
        }
        map.objects.push_back(std::move(object));
    }
    map.tiles.reserve(expected);
    Map.Reset_Iterator();
    while (auto* tile = Map.Iterate()) {
        const auto pos = tile->Fetch_CellID();
        int height = tile->Height;
        if (map.tiles.empty()) map.high = map.low = height;
        map.high = std::max(map.high, height);
        map.low = std::min(map.low, height);
        map.tiles.push_back({{pos.X, pos.Y}, int(tile->ITType), tile->SubTile, height, Map.In_Local_Radar(pos, false)});
        const auto index = pos.X + pos.Y * MAP_CELL_W;
        if (!overlays.empty() && overlays[index] != 255) {
            auto& entry = map.tiles.back();
            entry.overlay = overlays[index];
            entry.overlay_data = details.empty() ? 0 : details[index];
            ++map.overlays;
        }
    }
    if (int(map.tiles.size()) != expected) throw Error("map cell count differs from Map Size");
    if (visit) visit(map);
    return map;
}

int check_map(const char* name)
try {
    auto map = load_landscape(name);
    std::printf("ra2: MapClass %dx%d %s, %zu cells, %d stored tiles, height %d..%d, %d overlays\n",
                map.width, map.height, map.theater.c_str(), map.tiles.size(), map.stored,
                map.low, map.high, map.overlays);
    if (map.generated) {
        int water = 0, beach = 0;
        for (const auto& t : map.tiles) {
            water += t.local && map.water(t);
            beach += t.local && map.beach(t);
        }
        std::printf("ra2: generated terrain, %d water cells, %d beach cells\n", water, beach);
    }
    std::printf("ra2: ScenarioClass %zu starting points", map.starts.size());
    for (const auto& p : map.starts) std::printf(" (%d,%d)", p.x, p.y);
    std::putchar('\n');
    if (map.ignored_waypoints)
        std::printf("ra2: skipped %d off-grid non-player waypoints\n", map.ignored_waypoints);
    if (!map.objects.empty() || map.ignored_objects)
        std::printf("ra2: %zu map objects, %d skipped\n",
                    map.objects.size(), map.ignored_objects);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "ra2: terrain: %s\n", e.what());
    return 1;
}
} // namespace ra2::game
