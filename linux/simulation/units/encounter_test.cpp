// SPDX-License-Identifier: GPL-3.0-or-later
#include "checkpoint.h"
#include "battlefield.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "always.h"
#include "globals.h"
#include "_logic.h"
#include "_map.h"
#include "_rules.h"
#include "_tactica.h"
#include "classfactory.h"
#include "cstream.h"
#include "infantry.h"
#include "infatype.h"
#include "isun.h"
#include "logic.h"
#include "object.h"
#include "ra2enums.h"
#include "rules.h"
#include "saveload.h"
#include "savever.h"
#include "scenario.h"
#include "tracker.h"
#include "unit.h"

_COM_SMARTPTR_TYPEDEF(ILinkStream, __uuidof(ILinkStream));

namespace {
using namespace ra2::simulation::encounter;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
    std::abort(); } } while (false)

void initial(const State& state)
{
    CHECK(state.frame == 0 && state.result == Outcome::running);
    CHECK(state.cells.size() == 940);
    CHECK(std::count_if(state.cells.begin(), state.cells.end(),
        [](const Tile& c) { return c.local; }) == 507);
    CHECK(state.shots.empty());
    CHECK(state.vehicle.x == 13 && state.vehicle.y == 18 && !state.vehicle.moving);
    CHECK(state.infantry.x == 22 && state.infantry.y == 20);
    CHECK(state.vehicle.health == 220 && state.infantry.health == 120);
    CHECK(Logic.Count() == 2 && Houses.Count() == 2 && Units.Count() == 1 && Infantry.Count() == 1);
    // Values above 31 used to be outside the range of the TS DoType enum.
    static_assert(DO_CHEER == 32 && DO_AIR_DEATH_START == 34 && DO_SECONDARY_PRONE == 41 && DO_COUNT == 42);
    CHECK(Infantry[0]->Is_Idle_Doing(DO_CHEER));
    CHECK(!Infantry[0]->Is_Idle_Doing(DO_PARADROP));
    for (auto sequence : {DO_AIR_DEATH_START, DO_AIR_DEATH_FALLING, DO_AIR_DEATH_FINISH})
        CHECK(Infantry[0]->Is_Death_Doing(sequence));
    CHECK(!Infantry[0]->Is_Death_Doing(DO_SECONDARY_PRONE));
    CHECK(GameActive && PlayerPtr && Scen && Rule && TacticalMap);
}

void clear()
{
    CHECK(!GameActive && !PlayerPtr && !Scen && !Rule && !TacticalMap);
    CHECK(!Map.Array.Length() && !Map.RadarSurface && !Logic.Count() && !Houses.Count());
    CHECK(!Units.Count() && !Infantry.Count() && !Bullets.Count() && !ObjectsToDelete.Count());
}

void orders(State& state)
{
    initial(state);
    CHECK(!open(state));
    CHECK(!move(state,-1,0) && !move(state,65549,18) && !move(state,13,65554));
    CHECK(!move(state,0,0) && !move(state,state.infantry.x,state.infantry.y));
    CHECK(move(state,14,24));
    for (int i=0; i<31; ++i) CHECK(step(state));
    CHECK(state.vehicle.moving && state.vehicle.y > 18);
    CHECK(stop(state));
    for (int i=0; i<100; ++i) CHECK(step(state));
    CHECK(!state.vehicle.moving && state.vehicle.y < 24);
    CHECK(std::strcmp(state.vehicle.mission,"Guard") == 0);
    CHECK(reset(state));
    CHECK(attack(state));
    for (int i=0; i<300 && state.shots.empty(); ++i) CHECK(step(state));
    CHECK(!state.shots.empty() && state.vehicle.targeting);
    CHECK(reset(state)); // Closing while a projectile is in the logic list.
    initial(state);
    for (int i=0; i<300; ++i) CHECK(step(state));
    CHECK(state.shots.empty() && state.vehicle.health == 220 && state.infantry.health == 120);
}

using Trace = std::vector<int>;
Trace current_frame()
{
    Trace trace{Frame,Units.Count(),Infantry.Count(),Bullets.Count()};
    for (int i=0; i<Logic.Count(); ++i) {
        const auto* actor = Logic[i];
        const auto p = actor->Get_Coord();
        trace.insert(trace.end(),{int(actor->What_Am_I()),p.X,p.Y,p.Z,actor->Strength});
    }
    return trace;
}

Trace combat(State& state)
{
    initial(state);
    CHECK(attack(state) && state.vehicle.targeting);
    Trace trace;
    bool advanced = false, aiming = false, returned_fire = false, arc = false, residual = false;
    while (state.result == Outcome::running && state.frame < 600) {
        const int before = state.frame;
        CHECK(step(state) && state.frame == before+1);
        CHECK(Logic.Count() == Units.Count()+Infantry.Count()+Bullets.Count());
        CHECK(ObjectsToDelete.Count() == 0);
        CHECK(state.shots.size() == static_cast<std::size_t>(Bullets.Count()));
        advanced |= state.vehicle.moving && state.vehicle.x > 13;
        aiming |= state.vehicle.targeting && !std::strcmp(state.vehicle.mission,"Attack");
        returned_fire |= state.infantry.targeting && !std::strcmp(state.infantry.mission,"Attack");
        residual |= !state.infantry.health && !state.shots.empty();
        auto frame = current_frame();
        trace.insert(trace.end(),frame.begin(),frame.end());
        for (const auto& p : state.shots) {
            CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.altitude));
            arc |= p.altitude > 0;
        }
    }
    CHECK(advanced && aiming && returned_fire && arc && residual);
    CHECK(state.result == Outcome::vehicle && state.vehicle.health > 0 && state.vehicle.health < 220);
    CHECK(!state.infantry.health && !Infantry.Count() && state.shots.empty());
    CHECK(!attack(state) && !move(state,13,18) && !stop(state) && !step(state));
    return trace;
}

void in_memory(State& state)
{
    Checkpoint checkpoint;
    CHECK(!checkpoint.load(state) && checkpoint.frame() == -1);
    CHECK(reset(state) && attack(state));
    for (int i=0; i<101; ++i) CHECK(step(state));
    CHECK(!state.shots.empty() && checkpoint.save(state));
    auto saved = current_frame();
    for (int i=0; i<2; ++i) {
        CHECK(reset(state) && checkpoint.load(state));
        CHECK(current_frame() == saved && state.frame == checkpoint.frame());
        while (state.infantry.health && state.frame < 500) CHECK(step(state));
        CHECK(!state.infantry.health && !state.shots.empty());
    }
    // Replace the slot after one unit is gone. Preserve its last display
    // position, then allow the remaining shots to land before declaring a win.
    CHECK(checkpoint.save(state));
    auto dead = state.infantry;
    CHECK(reset(state) && checkpoint.load(state));
    CHECK(!state.infantry.health && state.infantry.x == dead.x && state.infantry.y == dead.y);
    while (!state.shots.empty() && state.frame < 500) CHECK(step(state));
    CHECK(state.result == Outcome::vehicle);
    CHECK(checkpoint.save(state) && reset(state) && checkpoint.load(state));
    CHECK(state.result == Outcome::vehicle && !step(state));
}

void map_checkpoint(State& state)
{
    Battlefield field;
    auto& map=field.map;
    map.width=24;
    map.height=20;
    map.local_x=map.local_y=2;
    map.local_width=20;
    map.local_height=12;
    map.theater="TEMPERATE";
    map.starts={{14,18},{23,20}};
    for (const auto& t : state.cells) {
        const int height=t.x==17 && t.y==24 ? 2 : 0;
        map.tiles.push_back({{t.x,t.y},0,0,height,t.local});
        field.terrain.emplace_back();
        if (t.x==15 && (t.y==20 || t.y==21)) {
            field.terrain.back()=ra2::tiles::TileInfo{t.y==20 ? LAND_WATER : LAND_ROCK,0,0,0,0};
            ++field.known;
        }
    }
    CHECK(field.known==2 && open(state,&field));
    auto terrain=[&] {
        CHECK(std::count_if(state.cells.begin(),state.cells.end(),
              [](const Tile& t) {return t.water && t.x==15 && t.y==20;})==1);
        CHECK(std::count_if(state.cells.begin(),state.cells.end(),
              [](const Tile& t) {return t.rock && t.x==15 && t.y==21;})==1);
        CHECK(std::count_if(state.cells.begin(),state.cells.end(),
              [](const Tile& t) {return t.height==2 && t.x==17 && t.y==24;})==1);
    };
    terrain();
    CHECK(state.vehicle.x==14 && state.infantry.x==23 && attack(state));
    for (int i=0; i<90; ++i) CHECK(step(state));
    Checkpoint slot;
    const int id=Scen->UniqueID;
    CHECK(slot.save(state));
    auto finish=[&] {
        Trace result;
        while (state.result==Outcome::running && state.frame<600) {
            CHECK(step(state));
            const auto frame=current_frame();
            result.insert(result.end(),frame.begin(),frame.end());
        }
        CHECK(state.result==Outcome::vehicle);
        return result;
    };
    auto trace=finish();
    CHECK(reset(state) && slot.load(state) && Scen->UniqueID==id);
    terrain();
    CHECK(finish()==trace);
    close();
    clear();
}

void incomplete_rules(State& state)
{
    CHECK(reset(state));
    Rule->RadApplicationDelay = 0;
    Rule->ElevationIncrement = 0;
    Rule->LeptonsPerSightIncrease = 0;
    for (int i=DO_FIRST; i<DO_COUNT; ++i) InfantryTypes[0]->DoControls[i].Count = 0;
    auto position = Units[0]->Get_Coord();
    position.Z = 200;
    CHECK(!Units[0]->Get_Sight_Bonus(position));
    CHECK(!Units[0]->Elevation_Distance(Infantry[0]));
    CHECK(!Units[0]->Elevation_Range_Bonus(Infantry[0]));
    CHECK(attack(state));
    while (state.result == Outcome::running && state.frame < 500) CHECK(step(state));
    CHECK(state.result == Outcome::vehicle && state.vehicle.health < state.vehicle.maximum);
}

constexpr const char path[] = "Encounter.sav";
constexpr const wchar_t title[] = L"Test encounter";

void read_game(State& state)
{
    SaveVersionInfo info;
    CHECK(Get_Savefile_Info(path,&info));
    CHECK(info.Get_Internal_Version() == int(ExpectedGameVersion));
    CHECK(!wcscmp(info.Get_Scenario_Description(),title));
    CHECK(!wcscmp(info.Get_Player_House(),L"Test side"));
    CHECK(info.Get_Campaign_Number()==1 && info.Get_Scenario_Number()==42);
    IStoragePtr doc;
    CHECK(StgOpenStorage(L"Encounter.sav", nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->OpenStream(L"CONTENTS", nullptr, STGM_SHARE_EXCLUSIVE, 0, &content) == S_OK);
    ILinkStreamPtr link;
    CHECK(link.CreateInstance(CLSID_CompressStream, nullptr, CLSCTX_INPROC | CLSCTX_LOCAL_SERVER) == S_OK);
    CHECK(link->Link_Stream(content) == S_OK);
    IStreamPtr stream(link);
    CHECK(open_saved(state,stream));
    CHECK(link->Unlink_Stream(nullptr)==S_OK);
}

// The test runner creates a private working directory and invokes both
// branches in distinct processes. Only the test has an on-disk load entry.
void roundtrip(bool writing, int frame)
{
    DWORD cookie = 0;
    CHECK(CoRegisterClassObject(CLSID_CompressStream, new TClassFactory<CStreamClass>,
                                CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie) == S_OK);
    State state;
    if (writing) {
        CHECK(open(state) && attack(state));
        for (int i=0; i<frame; ++i) CHECK(step(state));
        CHECK(Save_Game(path,title));
    } else {
        read_game(state);
    }
    CHECK(state.frame == frame && state.cells.size()==940);
    if (frame==27) CHECK(state.vehicle.moving);
    if (frame==101) CHECK(state.shots.size()==4 && state.infantry.targeting);
    if (frame==153) CHECK(!state.infantry.health && !state.shots.empty());
    for (;;) {
        for (int value : current_frame()) std::printf("%d ",value);
        std::puts("");
        if (state.result != Outcome::running) break;
        CHECK(state.frame < 500 && step(state));
    }
    CHECK(state.result == Outcome::vehicle && state.vehicle.health==100);
    close();
    clear();
    CHECK(CoRevokeClassObject(cookie)==S_OK);
}
} // namespace

int main(int argc, char** argv)
{
    using namespace ra2::simulation::encounter;
    if (argc==3) {
        bool writing = !std::strcmp(argv[1],"--save");
        CHECK(writing || !std::strcmp(argv[1],"--load"));
        roundtrip(writing,std::atoi(argv[2]));
        return 0;
    }
    CHECK(argc==1);
    State state;
    Frame = 37;
    CHECK(!reset(state) && !step(state) && !stop(state) && !attack(state));
    CHECK(open(state));
    orders(state);
    CHECK(reset(state));
    const auto continuous = combat(state);
    close();
    clear();
    CHECK(Frame == 37 && open(state));
    CHECK(continuous == combat(state));
    std::printf("ra2: %d combat frames matched after reopening, %d HP remaining\n",
                state.frame,state.vehicle.health);
    in_memory(state);
    incomplete_rules(state);
    close();
    close();
    clear();
    map_checkpoint(state);
    CHECK(Frame == 37 && !ScenarioClass::WasGameSaved);
}
