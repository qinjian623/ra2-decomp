// SPDX-License-Identifier: GPL-3.0-or-later
#include <climits>
#include <cstdio>
#include <cstring>
#include <vector>

#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "astar.h"
#include "cell.h"
#include "ccini.h"
#include "rules.h"
#include "scenario.h"
#include "xpipe.h"
#include "xstraw.h"

namespace {

// Only use data from this test. The legacy map readers trust their input.
constexpr char input[] =
    "[Map]\r\nSize=0,0,24,20\r\nLocalSize=2,2,20,12\r\n"
    "[Clear]\r\nFoot=1\r\nWheel=1\r\nFloat=0\r\n"
    "[Water]\r\nFoot=0\r\nWheel=0\r\nFloat=1\r\n"
    "[Header]\r\nStartX=0\r\nStartY=0\r\nWidth=24\r\nHeight=20\r\n"
    "NumberStartingPoints=2\r\nWaypoint1=13,18\r\nWaypoint2=22,20\r\n"
    "[Waypoints]\r\n0=18013\r\n1=20022\r\n";

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #condition); \
        return false; \
    } \
} while (false)

bool check_cells(MapClass &world)
{
    CHECK(world.Array.Length() == MAP_CELL_TOTAL);
    CHECK(!world.Is_Valid(Cell(0, 0)));
    CHECK(!world.In_Radar(Cell(0, 0)));
    std::vector<bool> visited(Map_Cell_Count());
    int count = 0;
    int local = 0;
    world.Reset_Iterator();
    while (auto *cell = world.Iterate()) {
        const Cell pos = cell->Fetch_CellID();
        CHECK(world.Is_Valid(pos) && world.In_Radar(pos));
        CHECK(&world[pos] == cell);
        CHECK(&world[pos.As_Coord()] == cell);
        CHECK(world.PlayRect_To_Cell(world.Cell_To_PlayRect(pos)) == pos);
        CHECK(world.LocalRect_To_Cell(world.Cell_To_LocalRect(pos)) == pos);
        const int index = Map_Cell_Index(pos);
        CHECK(index >= 0 && index < Map_Cell_Count() && !visited[index]);
        visited[index] = true;
        ++count;
        if (world.In_Local_Radar(pos)) ++local;
    }
    // Each pair of staggered rows contains 24 + 23 cells.
    CHECK(count == 20 * (24 + 23));
    CHECK(local == 507);
    std::printf("MapClass: %d cells, %d in local radar\n", count, local);
    return true;
}

bool check_waypoints(MapClass &world, ScenarioClass &scenario, const CCINIClass &ini)
{
    CHECK(scenario.ReadStartPoints(ini));
    scenario.Read_Waypoints(ini);
    CHECK(scenario.Width == world.PlayRect.Width && scenario.Height == world.PlayRect.Height);
    CHECK(scenario.NumberStartingPoints == 2);
    CHECK(!scenario.Is_Valid_Waypoint(2));
    for (int i = 0; i < scenario.NumberStartingPoints; ++i) {
        const Cell pos = scenario.Get_Waypoint_Cell(i);
        CHECK(world.Is_Valid(pos) && world.In_Local_Radar(pos));
        CHECK(scenario.StartingPoints[i] == Point2D(pos.X, pos.Y));
        CHECK(scenario.Get_Waypoint_CellClass(i) == &world[pos]);
        CHECK(world[pos].IsWaypoint);
        CHECK(scenario.Get_Waypoint_Coord(i).As_Cell() == pos);
    }
    return true;
}

bool check_movement(MapClass &world, Cell start)
{
    auto &neighbor = world[start + Cell(1, 0)];
    CHECK(neighbor.Is_Clear_To_Move(SPEED_FOOT, false, false));
    CHECK(!neighbor.Is_Clear_To_Move(SPEED_FLOAT, false, false));
    CHECK(world.Is_Clear_To_Move(start, 2, 2, SPEED_WHEEL, -1, MZONE_NORMAL, 0, false, false));
    neighbor.Land = LAND_WATER;
    neighbor.Recalc_Passability();
    CHECK(neighbor.Passability == PASSABLE_WATER);
    CHECK(!neighbor.Is_Clear_To_Move(SPEED_FOOT, false, false));
    CHECK(neighbor.Is_Clear_To_Move(SPEED_FLOAT, false, false));
    CHECK(!world.Is_Clear_To_Move(start, 2, 2, SPEED_WHEEL, -1, MZONE_NORMAL, 0, false, false));
    neighbor.Land = LAND_CLEAR;
    neighbor.Recalc_Passability();
    CHECK(neighbor.Passability == PASSABLE_LAND);
    return true;
}

bool check_terrain(MapClass &world, CCINIClass &ini)
{
    // Nonzero heights make Write_Binary_5 include every cell, spanning two LZO blocks.
    world.Reset_Iterator();
    while (auto *cell = world.Iterate()) {
        cell->Height = cell->Fetch_CellID().X == 17 ? 5 : 1;
    }
    std::vector<unsigned char> data(65536);
    BufferPipe output(data.data(), int(data.size()));
    const int length = world.Write_Binary_5(output);
    CHECK(length > 0 && length < int(data.size()));

    // Store the same sections used by the game's map writer, then parse the saved INI.
    Scen->Write_Waypoints(ini);
    CHECK(ini.Put_UUBlock("IsoMapPack5", data.data(), length));
    std::vector<char> text(65536);
    BufferPipe file(text.data(), int(text.size()));
    const int saved = ini.Save(file, false);
    CHECK(saved > length && saved < int(text.size()));
    CCINIClass loaded;
    BufferStraw source(text.data(), saved);
    CHECK(loaded.Load(source, false));
    CHECK(loaded.Get_Int("Waypoints", "0", 0) == 18013);
    CHECK(loaded.Get_Int("Waypoints", "1", 0) == 20022);
    std::vector<unsigned char> packed(data.size());
    CHECK(loaded.Get_UUBlock("IsoMapPack5", packed.data(), int(packed.size())) == length);
    CHECK(std::memcmp(packed.data(), data.data(), length) == 0);

    world.Reset_Iterator();
    while (auto *cell = world.Iterate()) cell->Height = 0;
    BufferStraw encoded(packed.data(), length);
    CHECK(world.Read_Binary_5(encoded));
    world.Reset_Iterator();
    while (auto *cell = world.Iterate()) {
        CHECK(cell->Height == (cell->Fetch_CellID().X == 17 ? 5 : 1));
    }
    std::printf("CCINIClass: two waypoints and %d bytes of IsoMapPack5 terrain\n", length);
    return true;
}

bool check_map(MapClass &world)
{
    CCINIClass ini;
    BufferStraw source(input, sizeof(input) - 1);
    CHECK(ini.Load(source, false));
    CHECK(Rule->Land_Types(ini));
    const Rect empty(0, 0, 0, 0);
    world.MapClass::Set_Map_Dimensions(ini.Get_Rect("Map", "Size", empty), true, 0, false);
    world.MapClass::Set_Local_Dimensions(ini.Get_Rect("Map", "LocalSize", empty));
    CHECK(check_cells(world));
    CHECK(check_waypoints(world, *Scen, ini));
    const Cell start = Scen->Get_Waypoint_Cell(0);
    const Cell end = Scen->Get_Waypoint_Cell(1);
    CHECK(check_movement(world, start));

    // Test_Cell_Walk supports a null unit and estimates distance via the subzone graph.
    const auto walk = [](Cell from, Cell to) {
        return Search.Test_Cell_Walk(from, to, nullptr, false, false, MZONE_NORMAL);
    };
    world.Fresh_Map();
    CHECK(world.Is_Same_Cell_Zone(start, end));
    CHECK(walk(start, start) == 0);
    const int direct = walk(start, end);
    CHECK(direct == 10 && walk(end, start) == direct);

    CHECK(check_terrain(world, ini));
    world.Fresh_Map();
    CHECK(!world.Is_Same_Cell_Zone(start, end));
    CHECK(walk(start, end) == INT_MAX);

    const Cell gap(17, 26);
    CHECK(world.In_Local_Radar(gap));
    CHECK(!world[gap].Is_Clear_To_Move(SPEED_FOOT, false, false, -1, MZONE_NORMAL, 1));
    world[gap].Height = 1;
    world.Fresh_Map();
    CHECK(world[gap].Is_Clear_To_Move(SPEED_FOOT, false, false, -1, MZONE_NORMAL, 1));
    CHECK(world.Is_Same_Cell_Zone(start, end));
    const int detour = walk(start, end);
    CHECK(detour > direct && detour < INT_MAX);
    std::printf("AStarClass: direct %d, ridge impassable, detour %d\n", direct, detour);
    return true;
}

} // namespace

int main()
{
    RulesClass rules;
    Rule = &rules;
    ScenarioClass scenario;
    Scen = &scenario;
    // Initialize the game's map without loading the display, theater or unit assets.
    Map.MapClass::One_Time();
    const bool ok = check_map(Map);
    Map.Free_Cells();
    Map.Shutdown();
    Scen = nullptr;
    Rule = nullptr;
    return ok ? 0 : 1;
}
