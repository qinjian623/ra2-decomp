// SPDX-License-Identifier: GPL-3.0-or-later
#include "terrain_board.h"
#include <climits>
#include <memory>
#include <utility>

#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "_tactica.h"
#include "tactical.h"
#include "astar.h"
#include "cell.h"
#include "ccini.h"
#include "classfactory.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "infatype.h"
#include "ilocos.h"
#include "rules.h"
#include "scenario.h"
#include "walk.h"
#include "xstraw.h"

namespace ra2::simulation {
namespace {

constexpr char input[] =
    "[Map]\r\nSize=0,0,24,20\r\nLocalSize=2,2,20,12\r\n"
    "[Clear]\r\nFoot=1\r\nWheel=1\r\nFloat=0\r\n"
    "[Water]\r\nFoot=0\r\nWheel=0\r\nFloat=1\r\n"
    "[Header]\r\nStartX=0\r\nStartY=0\r\nWidth=24\r\nHeight=20\r\n"
    "NumberStartingPoints=2\r\nWaypoint1=13,18\r\nWaypoint2=22,20\r\n"
    "[Waypoints]\r\n0=18013\r\n1=20022\r\n";

constexpr int ground = 0;
constexpr int ridge = 4;

// The engine consults the owner's threat map when optimizing diagonal moves.
// This unit is never submitted to the game's combat or AI logic.
struct Walker {
    InfantryTypeClass type{"TerrainInfantry"};
    HouseTypeClass country{"TerrainHouse"};
    HouseClass owner{&country};
    std::unique_ptr<InfantryClass> unit;

    Walker()
    {
        type.Locomotor = CLSID_WalkLocomotion;
        type.MaxSpeed = MPH_MEDIUM;
        unit = std::make_unique<InfantryClass>(&type, &owner);
    }
};

struct GameMap {
    int saved_frame = Frame;
    GroundType clear_rules = Ground[LAND_CLEAR];
    GroundType water_rules = Ground[LAND_WATER];
    RulesClass rules;
    ScenarioClass scenario;
    std::unique_ptr<Tactical> tactical;
    CCINIClass ini;
    DWORD factory_cookie = 0;
    std::unique_ptr<Walker> walker;
};

std::unique_ptr<GameMap> active;

Point point(Cell pos)
{
    return {pos.X, pos.Y};
}

void read_position(Board &board)
{
    const auto pos = active->walker->unit->Get_Coord();
    board.walker_x = double(pos.X) / CELL_LEPTON_W - 0.5;
    board.walker_y = double(pos.Y) / CELL_LEPTON_H - 0.5;
}

void cancel_motion()
{
    auto &unit = *active->walker->unit;
    // The walk locomotor reserves a spot in the next cell before moving there.
    // Release it before clearing the head-to coordinate, even on mid-step edits.
    unit.Locomotion->Mark_All_Occupation_Bits(MARK_UP);
    unit.Locomotion->Limbo();
    unit.Assign_Destination(nullptr);
    unit.Set_Speed(0.0);
}

CellClass *editable(Point p)
{
    // Is_Valid indexes the map array directly. Check before narrowing to short.
    if (!active || p.x < 0 || p.y < 0 || p.x >= MAP_CELL_W || p.y >= MAP_CELL_H)
        return nullptr;
    const Cell pos(p.x, p.y);
    if (!Map.Is_Valid(pos) || !Map.In_Local_Radar(pos, false)) return nullptr;
    auto &cell = Map[pos];
    return cell.Land == LAND_WATER ? nullptr : &cell;
}

std::vector<Point> find_route(Cell start, Cell goal)
{
    auto &unit = *active->walker->unit;
    // Find_Path writes commands into caller storage. This fixed board has only
    // 507 local cells, no bridges or tunnels. The engine tracks up to 2000 heights.
    constexpr int capacity = 2000;
    FacingType commands[capacity]{};
    const auto *path = Search.Find_Path(start, goal, &unit, commands, -1, MZONE_NORMAL,
                                        AStarClass::AVOIDANCE_NONE);
    if (!path || path->Start != start || path->Command != commands ||
        path->Length < 2 || path->Length > capacity || commands[path->Length - 1] != FACING_NONE)
        return {};

    std::vector<Point> route;
    route.reserve(path->Length);
    Cell pos = start;
    route.push_back(point(pos));
    for (int i = 0; i < path->Length - 1; ++i) {
        if (commands[i] < FACING_FIRST || commands[i] >= FACING_COUNT) return {};
        const Cell next = Follow_Path(pos, 1, &commands[i]);
        if (!Map.In_Radar(next) || !Map.In_Local_Radar(next) ||
            unit.Can_Enter_Cell(&Map[next], commands[i], Map[pos].Height, &Map[pos], true) != MOVE_OK)
            return {};
        route.push_back(point(next));
        pos = next;
    }
    if (pos != goal) return {};
    return route;
}

void update(Board &board)
{
    const Cell start = Scen->Get_Waypoint_Cell(0);
    const Cell goal = Scen->Get_Waypoint_Cell(1);
    board.start = point(start);
    board.goal = point(goal);
    board.walking = false;
    board.arrived = false;
    read_position(board);
    const int distance = Search.Test_Cell_Walk(start, goal, nullptr, false, false, MZONE_NORMAL);
    board.distance = distance == INT_MAX ? -1 : distance;
    board.route = find_route(start, goal);

    const int zone = Map.Get_Cell_Zone(&start, MZONE_NORMAL);
    board.tiles.clear();
    Map.Reset_Iterator();
    while (auto *cell = Map.Iterate()) {
        const Cell pos = cell->Fetch_CellID();
        // Use the unraised map footprint so edge cells can also be lowered again.
        const bool local = Map.In_Local_Radar(pos, false);
        const Terrain terrain = cell->Land == LAND_WATER ? Terrain::water :
                                cell->Height == ridge ? Terrain::ridge : Terrain::plain;
        const bool reachable = local && cell->Is_Clear_To_Move(
            SPEED_FOOT, false, false, zone, MZONE_NORMAL, ground, false);
        board.tiles.push_back({point(pos), terrain, local, reachable});
    }
}

void recalculate(Board &board)
{
    Map.Zone_Reset();
    Map.Reset_All_Subzones();
    update(board);
}

bool set_endpoint(Board &board, Point p, int index)
{
    auto *cell = editable(p);
    if (!cell || cell->Height != ground) return false;
    const Cell pos = cell->Fetch_CellID();
    if (pos == Scen->Get_Waypoint_Cell(1 - index)) return false;
    stop_walk(board);
    if (!cell->Is_Clear_To_Move(SPEED_FOOT, false, false, -1, MZONE_NORMAL, ground))
        return false;
    Scen->Get_Waypoint_CellClass(index)->IsWaypoint = false;
    Scen->Set_Waypoint(index, pos);
    Scen->StartingPoints[index] = Point2D(pos.X, pos.Y);
    cell->IsWaypoint = true;
    if (index == 0) active->walker->unit->Set_Coord(Scen->Get_Waypoint_Coord(0));
    update(board);
    return true;
}

} // namespace

bool open(Board &board)
{
    if (active || GameActive || Rule || Scen || TacticalMap || Map.Array.Length()) return false;
    auto game = std::make_unique<GameMap>();
    BufferStraw source(input, sizeof(input) - 1);
    if (!game->ini.Load(source, false)) return false;

    active = std::move(game);
    Rule = &active->rules;
    Scen = &active->scenario;
    active->tactical = std::make_unique<Tactical>();
    TacticalMap = active->tactical.get();
    Map.MapClass::One_Time();
    const Rect empty(0, 0, 0, 0);
    Map.MapClass::Set_Map_Dimensions(active->ini.Get_Rect("Map", "Size", empty), true, ground, false);
    // As in startup.cpp, let the original infantry constructor create and link
    // its walk locomotor through the game's class factory.
    auto *factory = new TClassFactory<WalkLocomotionClass>;
    factory->AddRef();
    const auto hr = CoRegisterClassObject(CLSID_WalkLocomotion, factory, CLSCTX_INPROC_SERVER,
                                         REGCLS_MULTIPLEUSE, &active->factory_cookie);
    factory->Release();
    if (SUCCEEDED(hr) && Rule->Land_Types(active->ini)) {
        active->walker = std::make_unique<Walker>();
        if (reset(board)) return true;
    }
    close();
    return false;
}

void close()
{
    if (!active) return;
    if (active->walker && Scen->Is_Valid_Waypoint(0)) cancel_motion();
    active->walker.reset();
    if (active->factory_cookie) CoRevokeClassObject(active->factory_cookie);
    Map.Free_Cells();
    Map.Shutdown();
    Map.Array.Clear();
    Ground[LAND_CLEAR] = active->clear_rules;
    Ground[LAND_WATER] = active->water_rules;
    Frame = active->saved_frame;
    active->tactical.reset();
    TacticalMap = nullptr;
    Scen = nullptr;
    Rule = nullptr;
    active.reset();
}

bool reset(Board &board)
{
    if (!active) return false;
    if (Scen->Is_Valid_Waypoint(0)) cancel_motion();
    Map.Reset_Iterator();
    while (auto *cell = Map.Iterate()) {
        const Cell pos = cell->Fetch_CellID();
        cell->IsWaypoint = false;
        cell->Height = pos.X == gap.x && pos.Y != gap.y ? ridge : ground;
    }
    if (!Scen->ReadStartPoints(active->ini)) return false;
    Scen->Read_Waypoints(active->ini);
    // Set_Local_Dimensions derives the unit's IsInPlayfield from its coordinates.
    active->walker->unit->Set_Coord(Scen->Get_Waypoint_Coord(0));
    Map.MapClass::Set_Local_Dimensions(active->ini.Get_Rect("Map", "LocalSize", Rect(0, 0, 0, 0)));
    Map.Fresh_Map();

    // Without theater templates Fresh_Map assigns LAND_CLEAR. Declare the lake
    // after that pass, copying the engine's passability as Recalc_Attributes does.
    for (int x = 26; x <= 28; ++x) {
        for (int y = 15; y <= 17; ++y) {
            const Cell pos(x, y);
            auto &cell = Map[pos];
            cell.Land = LAND_WATER;
            cell.Recalc_Passability();
            Map.CellZones[Map.Get_Cell_Zone_Index(pos)].Passability = cell.Passability;
        }
    }
    recalculate(board);
    return true;
}

bool toggle(Board &board, Point p)
{
    auto *cell = editable(p);
    if (!cell || cell->IsWaypoint) return false;
    stop_walk(board);
    cell->Height = cell->Height == ground ? ridge : ground;
    cell->Recalc_Attributes();
    recalculate(board);
    return true;
}

bool set_start(Board &board, Point p)
{
    return set_endpoint(board, p, 0);
}

bool set_goal(Board &board, Point p)
{
    return set_endpoint(board, p, 1);
}

void stop_walk(Board &board)
{
    board.walking = false;
    board.arrived = false;
    if (!active) return;
    cancel_motion();
    active->walker->unit->Set_Coord(Scen->Get_Waypoint_Coord(0));
    read_position(board);
}

bool begin_walk(Board &board)
{
    if (!active) return false;
    stop_walk(board);
    if (board.distance < 0 || board.route.empty()) return false;
    auto &unit = *active->walker->unit;
    unit.Assign_Destination(Scen->Get_Waypoint_CellClass(1));
    board.walking = unit.Locomotion->Is_Moving();
    return board.walking;
}

bool step_walk(Board &board)
{
    if (!active || !board.walking) return false;
    auto &unit = *active->walker->unit;
    ++Frame;
    board.walking = unit.Locomotion->Process();
    read_position(board);
    if (!board.walking) {
        board.arrived = unit.Get_Cell() == Scen->Get_Waypoint_Cell(1);
        cancel_motion();
    }
    return true;
}

} // namespace ra2::simulation
