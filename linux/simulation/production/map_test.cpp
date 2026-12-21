// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_save.h"
#include "components.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "ramp.hh"
#include "replay.h"
#include "../units/battlefield.h"
#include "../../native/game_archive.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
using namespace ra2::simulation::production;
using ra2::simulation::encounter::Battlefield;
#define CHECK(e) do { if (!(e)) { \
    std::fprintf(stderr, "map test:%d: %s\n", __LINE__, #e); \
    std::abort(); } } while (0)

int id(const State& state,Item item,bool enemy=false)
{
    for (const auto& actor : state.actors)
        if (actor.item==item && actor.enemy==enemy) return actor.id;
    return -1;
}

void tick(State& state, int n)
{
    while (--n>=0 && !state.finished()) CHECK(step(state));
}

void print(const State& state)
{
    std::printf("map %llu frame %d cells %zu credits %d ore %d squads %d actors %zu: ",
                (unsigned long long)state.map_id,state.frame,state.cells.size(),
                state.credits,state.ore,state.squads,state.actors.size());
    for (const auto& a : state.actors)
        std::printf("%d(%d,%d,%g) ",a.id,int(a.x),int(a.y),a.altitude);
    std::puts("");
}

void exercise(const Battlefield& field, bool battle, const std::string& mode)
{
    State state;
    CHECK(open(state,battle,&field));
    struct Cleanup { ~Cleanup() { close(); } } cleanup;
    CHECK(state.map_id && state.cells.size()==field.map.tiles.size() && state.ore==48);
    CHECK(state.actors.size()==(battle ? 4 : 1));
    CHECK(state.map_id==ra2::simulation::encounter::terrain_id(field));
    Replay log;
    if (mode=="read") {
        CHECK(log.load(state)==ReplayResult::ok);
    } else {
        CHECK(log.issue(state,Action::order,Item::barracks));
        tick(state,130);
        CHECK(state.ready==Item::barracks);
        bool placed=false;
        for (const auto& cell : state.cells) {
            if (cell.local && can_place(cell.x,cell.y)) {
                CHECK(log.issue(state,Action::place,0,cell.x,cell.y));
                placed=true;
                break;
            }
        }
        CHECK(placed);
        CHECK(log.issue(state,Action::order,Item::infantry));
        if (battle) {
            int car=id(state,Item::vehicle);
            CHECK(log.assign(state,4,{car,id(state,Item::infantry)}));
            CHECK(log.issue(state,Action::attack,car,id(state,Item::yard,true)));
        }
        tick(state,15);
        Checkpoint checkpoint;
        CHECK(checkpoint.save());
        int before=state.frame;
        tick(state,3);
        CHECK(checkpoint.load(state));
        CHECK(state.frame==before);
        tick(state,145);
        CHECK(id(state,Item::infantry)>=0);
        if (battle) CHECK(id(state,Item::barracks,true)>=0);
        if (mode=="write") CHECK(log.save(state)==ReplayResult::ok);
    }
    print(state);
    tick(state,42);
    print(state);
}

void slope_tests(Battlefield field)
{
    // A single step separates the starts. The real mover recalculates cell
    // attributes as it goes. The next unit must still be able to cross.
    for (auto& tile : field.map.tiles) tile.height=tile.pos.x>=18;
    for (bool known : {false,true}) {
        if (known) {
            for (std::size_t i=0; i<field.terrain.size(); ++i) {
                bool slope=field.map.tiles[i].pos.x==17;
                field.terrain[i]=ra2::tiles::TileInfo{slope ? LAND_ROAD : LAND_CLEAR,
                    slope ? RAMP_WEST : RAMP_NONE,0,0,0};
            }
            field.known=int(field.terrain.size());
        }
        auto check_slope=[&] {
            InvalidCell.Recalc_Attributes();
            CHECK(Map.Get_Cell_Zone_Index(Cell(-1,-1))==0);
            CHECK(Map.Get_Cell_Zone_Index(Cell(511,511))==Map.CellZoneCount-1);
            for (int y=15; y<=21; ++y) {
                auto& cell=Map[Cell(17,y)];
                cell.Recalc_Attributes();
                CHECK(cell.Ramp==RAMP_WEST);
                CHECK(cell.Land==(known ? LAND_ROAD : LAND_CLEAR));
            }
        };
        State state;
        CHECK(open(state,true,&field));
        check_slope();
        int vehicle=id(state,Item::vehicle);
        auto reached=[&](int x) {
            for (const auto& a : state.actors) {
                if (a.id==vehicle) return a.x==x && a.y==18 && !a.moving;
            }
            return false;
        };
        CHECK(move(state,Item::vehicle,0,20,18));
        tick(state,145);
        CHECK(reached(20));
        check_slope();
        Checkpoint quick;
        CHECK(quick.save());
        for (int i=0; i<2; ++i) {
            if (i) CHECK(quick.load(state) && reached(20));
            check_slope();
            CHECK(move(state,Item::vehicle,0,16,18));
            tick(state,145);
            CHECK(reached(16));
            check_slope();
        }
        tick(state,2200);
        CHECK(state.result==Outcome::defeat && state.squads>0 && state.squads<24);
        close();
    }

    // An installed terrain definition with no ramp wins over the inferred
    // slope. Do not open up cliffs when a real theater is available.
    for (auto& t : field.terrain) t->ramp=RAMP_NONE;
    State state;
    CHECK(open(state,true,&field));
    CHECK(Map[Cell(17,18)].Ramp==RAMP_NONE);
    close();
    field.terrain.front()->ramp=RAMP_COUNT;
    CHECK(!open(state,false,&field));
    CHECK(open(state,false));
    close();
}

void production_on_hill(Battlefield field)
{
    // A high plateau needs the projected shroud cells as well as the ore
    // itself revealed before the engine will dispatch a harvester.
    for (auto& tile : field.map.tiles) tile.height=4;
    State state;
    CHECK(open(state,false,&field));
    const auto yard=state.actors.front();
    CHECK(yard.altitude==4);
    auto build=[&](Item item,int dx,int dy) {
        CHECK(order(state,item));
        for (int i=0; i<600 && state.ready!=item; ++i) CHECK(step(state));
        CHECK(state.ready==item && place(state,int(yard.x)+dx,int(yard.y)+dy));
    };
    CHECK(repair(state,Item::yard));
    tick(state,52);
    build(Item::barracks,-3,1);
    build(Item::workshop,3,-1);
    build(Item::power,-2,-2);
    CHECK(order(state,Item::infantry) && order(state,Item::vehicle));
    tick(state,380);
    CHECK(id(state,Item::infantry)>0 && id(state,Item::vehicle)>0);
    build(Item::refinery,0,4);
    int delivered=0;
    for (int i=0; i<8000 && delivered<48; ++i) {
        const int cargo=state.cargo;
        CHECK(step(state));
        if (state.cargo<cargo) {
            CHECK(cargo==4 && state.cargo==0);
            delivered+=cargo;
        }
        CHECK(state.ore+state.cargo+delivered==48);
    }
    CHECK(delivered==48 && state.ore==0 && id(state,Item::harvester)>0);
    close();
}

void terrain_tests(Battlefield field)
{
    namespace encounter=ra2::simulation::encounter;
    auto set=[&](int x,int y,int land,int ramp) {
        for (std::size_t i=0; i<field.map.tiles.size(); ++i) {
            auto p=field.map.tiles[i].pos;
            if (p.x==x && p.y==y) {
                field.terrain[i]=ra2::tiles::TileInfo{land,ramp,0,0,0};
                ++field.known;
                return;
            }
        }
        CHECK(false);
    };
    auto before=encounter::terrain_id(field);
    set(13,19,LAND_WATER,0);
    set(14,18,LAND_CLEAR,3);
    auto changed=encounter::terrain_id(field);
    CHECK(before!=changed);
    State state;
    CHECK(open(state,false,&field));
    auto home=state.actors.front();
    auto outside=[&](int x,int y) {
        return x<home.x || x>=home.x+home.width || y<home.y || y>=home.y+home.height;
    };
    CHECK(outside(13,19) && outside(14,18) && outside(13,18));
    Checkpoint quick;
    CHECK(quick.save());
    Replay log;
    CHECK(log.load(state)==ReplayResult::missing);
    CHECK(order(state,Item::barracks));
    tick(state,130);
    CHECK(!can_place(13,19) && !can_place(14,18) && !can_place(13,18));
    close();

    field.map.starts.resize(1);
    CHECK(open(state,false,&field) && !state.two_bases);
    CHECK(!quick.load(state) && state.map_id!=changed);
    CHECK(step(state));
    close();
    CHECK(!open(state,true,&field));
    for (auto& t : field.terrain) t=ra2::tiles::TileInfo{LAND_WATER,0,0,0,0};
    field.known=int(field.terrain.size());
    CHECK(!open(state,false,&field));
    CHECK(open(state,true) && !state.map_id);
    CHECK(log.load(state)==ReplayResult::missing);
    close();
}
} // namespace

int main(int argc, char** argv)
{
    CHECK(argc==3);
    ra2::EngineComponents components;
    CHECK(components);
    ra2::game::Packages packages;
    packages.mount_core();
    Battlefield field;
    field.map=ra2::game::load_landscape(argv[1]);
    field.terrain.resize(field.map.tiles.size());
    if (std::string(argv[2])=="production") {
        production_on_hill(field);
        return 0;
    }
    if (std::string(argv[2])=="terrain") {
        terrain_tests(field);
        slope_tests(field);
        return 0;
    }
    exercise(field,false,argv[2]);
    if (field.map.starts.size()>1) exercise(field,true,argv[2]);
}
