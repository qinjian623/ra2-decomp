// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_save.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "_logic.h"
#include "_map.h"
#include "_rules.h"
#include "_script.h"
#include "building.h"
#include "builtype.h"
#include "factory.h"
#include "house.h"
#include "logic.h"
#include "rules.h"
#include "scheme.h"
#include "team.h"
#include "tiberium.h"
#include "tracker.h"
#include "unit.h"

namespace {
using namespace ra2::simulation::production;
constexpr Item yard = Item::yard, none = Item::none, barracks = Item::barracks, workshop = Item::workshop;
constexpr Item vehicle = Item::vehicle, infantry = Item::infantry;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
    std::abort(); } } while (false)

int count(const State& state, Item item)
{
    return std::count_if(state.actors.begin(),state.actors.end(),
                         [&](const Actor& actor){return actor.item==item;});
}

void advance(State& state, int frames)
{
    while (frames--) {
        int before = state.frame;
        CHECK(step(state) && state.frame==before+1);
        CHECK(state.credits==PlayerPtr->Available_Money() && state.credits>=0);
        CHECK(std::size_t(Logic.Count())==state.actors.size()+state.shots.size());
        CHECK(!ObjectsToDelete.Count());
    }
}

void clean()
{
    CHECK(!GameActive && !Rule && !PlayerPtr && !Scen && !Logic.Count());
    CHECK(!BuildingTypes.Count() && !Buildings.Count() && !Factories.Count());
    CHECK(!Tiberiums.Count() && !OverlayTypes.Count());
    CHECK(!Infantry.Count() && !Units.Count() && !ColorSchemes.Count());
    CHECK(!Bullets.Count() && !Scripts.Count() && !ScriptTypes.Count());
    CHECK(!Teams.Count() && !TeamTypes.Count() && !TaskForces.Count());
    CHECK(!Map.Array.Length() && !Map.RadarSurface && Frame==17);
}

void construction(State& state)
{
    CHECK(!state.frame && state.credits==1200 && state.cells.size()==940);
    CHECK(count(state,yard)==1 && Buildings.Count()==1);
    CHECK(!order(state,none) && !order(state,yard));
    CHECK(!order(state,infantry) && !order(state,vehicle));
    CHECK(!cancel(state,barracks) && !suspend(state,barracks) && !place(state,13,19));
    CHECK(order(state,barracks) && !order(state,barracks) && !order(state,workshop));
    CHECK(PlayerPtr->BuildingFactory && Buildings.Count()==2 && count(state,barracks)==0);
    advance(state,26);
    auto offer = state.offers[int(barracks)];
    CHECK(offer.percent>0 && offer.percent<100 && state.credits<1200);
    int balance = state.credits;
    CHECK(suspend(state,barracks) && !suspend(state,barracks));
    advance(state,25);
    CHECK(state.offers[int(barracks)].percent==offer.percent && state.credits==balance);
    CHECK(order(state,barracks));
    advance(state,15);
    CHECK(state.credits<balance && cancel(state,barracks));
    CHECK(state.credits==1200 && Buildings.Count()==1 && !Factories.Count());

    CHECK(reset(state) && order(state,barracks));
    advance(state,130);
    CHECK(state.ready==barracks && state.credits==1200-offer.cost);
    CHECK(!place(state,16,18) && !place(state,65549,19) && !place(state,-1,10));
    CHECK(!place(state,0,0) && state.ready==barracks);
    CHECK(cancel(state,barracks) && state.credits==1200 && !Factories.Count());

    // A yard pays the house periodically. A factory without cash must hold
    // progress and resume automatically when the original AI credits it.
    CHECK(reset(state));
    PlayerPtr->Credits = 0;
    CHECK(order(state,barracks));
    advance(state,25);
    CHECK(state.credits==0 && state.offers[int(barracks)].phase==Phase::funds);
    advance(state,400);
    CHECK(state.ready==barracks && state.credits==80);
}

void build(State& state, Item item, int x, int y)
{
    CHECK(order(state,item));
    for (int i=0; i<300 && state.ready==none; ++i) advance(state,1);
    CHECK(state.ready==item && can_place(x,y) && place(state,x,y));
    CHECK(!place(state,x,y) && !order(state,item));
    CHECK(!PlayerPtr->BuildingFactory && count(state,item)==1);
}

void parallel_orders(State& state)
{
    CHECK(reset(state));
    build(state,barracks,13,19);
    build(state,workshop,19,17);
    CHECK(order(state,infantry) && order(state,infantry) && order(state,infantry));
    CHECK(cancel(state,infantry) && state.offers[int(infantry)].count==2);
    CHECK(order(state,vehicle) && order(state,vehicle));
    CHECK(Factories.Count()==2 && Infantry.Count()==1 && Units.Count()==1);
    CHECK(!count(state,vehicle) && !count(state,infantry));
    CHECK(!move(state,vehicle,0,20,20));
    advance(state,30);
    CHECK(suspend(state,vehicle));
    advance(state,45);
    CHECK(count(state,infantry)==1 && !count(state,vehicle));
    CHECK(order(state,vehicle) && state.offers[int(vehicle)].count==2);

    bool drove_out = false;
    for (int i=0; i<550; ++i) {
        advance(state,1);
        for (const auto& actor : state.actors)
            drove_out |= actor.item==vehicle && actor.moving;
    }
    CHECK(drove_out && !Factories.Count() && count(state,vehicle)==2 && count(state,infantry)==2);
    CHECK(!move(state,vehicle,0,16,18) && !move(state,infantry,-1,20,20));
    CHECK(move(state,vehicle,0,25,16) && move(state,infantry,0,16,23));
    advance(state,300);
    for (const auto& actor : state.actors) {
        if (actor.index!=0) continue;
        if (actor.item==vehicle) CHECK(int(actor.x+0.5)==25 && int(actor.y+0.5)==16);
        if (actor.item==infantry) CHECK(int(actor.x+0.5)==16 && int(actor.y+0.5)==23);
    }
    std::printf("ra2: built two structures and deployed four units after %d ticks, %d credits\n",
                state.frame,state.credits);
}

void pending_mission(State& state)
{
    CHECK(reset(state));
    // A guard may evaluate another unit before it begins its first order.
    auto* pending=new UnitClass(UnitTypes[0],PlayerPtr);
    CHECK(pending->CurrentMission==MISSION_NONE && pending->MissionQueue==MISSION_NONE);
    CHECK(pending->Current_Mission_Control().Mission==MISSION_NONE);
    pending->QueueMission(MISSION_GUARD,false);
    CHECK(pending->CurrentMission==MISSION_NONE && pending->MissionQueue==MISSION_GUARD);
    CHECK(&pending->Current_Mission_Control()==&MissionControl[MISSION_GUARD]);
    delete pending;
}

void economy(State& state)
{
    CHECK(reset(state));
    CHECK(state.supply==80 && state.drain==0 && state.ore==48 && state.cargo==0);
    CHECK(!harvest(state) && !sell(state,yard) && !repair(state,Item::power));
    CHECK(repair(state,yard) && state.actors.front().repairing);
    Rule->RepairRate = 0;
    advance(state,8);
    Rule->RepairRate = 0.008;
    Rule->RepairStep = 0;
    advance(state,8);
    CHECK(state.supply==80 && state.credits==1200);
    Rule->RepairStep = 20;
    advance(state,50);
    CHECK(state.supply==100 && state.credits==1160 && state.actors.front().health==400);
    CHECK(!repair(state,yard));

    build(state,Item::refinery,16,22);
    bool loaded = false, unloaded = false;
    int deliveries = 0, extracted = 0;
    for (int i=0; i<6500 && extracted<48; ++i) {
        const auto cargo = state.cargo;
        const auto stock = state.ore;
        const auto cash = state.credits;
        advance(state,1);
        if (state.cargo>cargo) {
            CHECK(state.cargo-cargo==stock-state.ore && state.cargo<=4);
            loaded=true;
        } else if (state.cargo<cargo) {
            CHECK(cargo==4 && state.cargo==0 && Units.Count()==1);
            CHECK(Units[0]->Get_Mission()==MISSION_UNLOAD);
            CHECK(state.credits-cash==160 || state.credits-cash==280);
            unloaded=true;
            extracted += cargo;
            ++deliveries;
        }
        CHECK(state.ore + state.cargo + extracted==48);
    }
    CHECK(loaded && unloaded && extracted==48 && deliveries==12);
    CHECK(state.ore==0 && state.cargo==0 && count(state,Item::harvester)==1);
    std::printf("ra2: %d refinery deliveries from %d ore, %d credits from mining\n",
                deliveries,extracted,extracted*40);
    advance(state,50);
    CHECK(state.drain==60 && state.supply==100);
    // HouseClass also handles partial rules that omit the BuildConst list.
    Rule->BuildConst.Clear();
    build(state,workshop,19,17);
    advance(state,40);
    CHECK(state.drain==105 && PlayerPtr->Power_Fraction()<1.0);
    build(state,Item::power,14,16);
    advance(state,50);
    CHECK(state.supply==200 && PlayerPtr->Power_Fraction()==1.0);
    const int before=state.credits;
    CHECK(sell(state,Item::power) && !sell(state,Item::power));
    advance(state,50);
    CHECK(count(state,Item::power)==0 && state.supply==100 && state.drain==105);
    CHECK(state.credits-before==80 || state.credits-before==200);
    CHECK(sell(state,Item::refinery));
    advance(state,60);
    CHECK(!count(state,Item::refinery) && state.drain==45 && !harvest(state));
}

Actor actor(const State& state, Item kind, bool enemy=false)
{
    for (const auto& a : state.actors) if (a.item==kind && a.enemy==enemy) return a;
    CHECK(false);
    return {};
}

void battle(State& state)
{
    CHECK(open(state,true) && !open(state));
    CHECK(state.result==Outcome::running && count(state,yard)==2);
    const int home=actor(state,yard).id, rival=actor(state,yard,true).id;
    const int car=actor(state,vehicle).id, soldier=actor(state,infantry).id;
    CHECK(!attack(state,car,home) && !attack(state,soldier,car) && !attack(state,rival,home));
    CHECK(!guard(state,home) && !stop(state,rival) && !stop(state,-1));
    CHECK(guard(state,car));
    advance(state,1);
    CHECK(std::strcmp(actor(state,vehicle).mission,"Area Guard")==0);
    CHECK(stop(state,car));
    advance(state,1);
    CHECK(std::strcmp(actor(state,vehicle).mission,"Stop")==0);
    CHECK(attack(state,car,rival) && attack(state,soldier,rival));
    bool fired=false, damaged=false;
    while (!state.finished() && state.frame<900) {
        advance(state,1);
        fired |= !state.shots.empty();
        if (!state.finished()) damaged |= actor(state,yard,true).health<400;
    }
    CHECK(fired && damaged && state.result==Outcome::victory && count(state,yard)==1);
    CHECK(!step(state) && !order(state,barracks) && !move(state,vehicle,0,17,13));
    const int won=state.frame;
    CHECK(reset(state) && state.result==Outcome::running && state.frame==0);
    advance(state,260);
    CHECK(actor(state,barracks,true).health==400);
    CHECK(!sell(state,barracks) && !repair(state,barracks) && !order(state,infantry));
    CHECK(state.offers[int(barracks)].phase==Phase::available);
    const auto hostile=actor(state,infantry,true);
    CHECK(!move(state,infantry,hostile.index,17,13) && !attack(state,hostile.id,actor(state,yard).id));
    bool trained=false, deployed=false, assigned=false;
    while (!state.finished() && state.frame<2200) {
        advance(state,1);
        trained |= Houses[1]->UnitFactory!=nullptr;
        assigned |= Teams.Count()>0 && Scripts.Count()>0;
        for (const auto& a : state.actors) deployed |= a.item==vehicle && a.enemy;
    }
    CHECK(trained && assigned && deployed && state.squads>=2 && state.result==Outcome::defeat);
    CHECK(actor(state,workshop,true).enemy && !step(state));
    std::printf("ra2: skirmish victory at %d, defeat at %d against %d teams\n",
                won,state.frame,state.squads);
    CHECK(reset(state) && order(state,barracks));
    advance(state,130);
    CHECK(count(state,barracks)==1 && state.ready==barracks && place(state,13,19));
    CHECK(count(state,barracks)==2 && order(state,infantry) && order(state,workshop));
    while (!Teams.Count() && state.frame<400) advance(state,1);
    CHECK(order(state,infantry));
    CHECK(Teams.Count()>0 && Factories.Count()>0);
    close();
    clean();
}

void compare(const State& a, const State& b)
{
    CHECK(a.frame==b.frame && a.credits==b.credits && a.supply==b.supply && a.drain==b.drain);
    CHECK(a.ore==b.ore && a.cargo==b.cargo && a.deposits.size()==b.deposits.size());
    CHECK(a.squads==b.squads && a.result==b.result && a.ready==b.ready);
    for (std::size_t i=0; i<a.deposits.size(); ++i) {
        const auto& x=a.deposits[i];
        const auto& y=b.deposits[i];
        CHECK(x.x==y.x && x.y==y.y && x.amount==y.amount);
    }
    for (std::size_t i=0; i<a.offers.size(); ++i) {
        const auto& x=a.offers[i];
        const auto& y=b.offers[i];
        CHECK(x.phase==y.phase && x.cost==y.cost && x.count==y.count && x.percent==y.percent);
    }
    CHECK(a.actors.size()==b.actors.size() && a.shots.size()==b.shots.size());
    for (std::size_t i=0; i<a.actors.size(); ++i) {
        const auto& x=a.actors[i];
        const auto& y=b.actors[i];
        CHECK(x.item==y.item && x.index==y.index && x.id==y.id && x.enemy==y.enemy);
        CHECK(x.health==y.health && x.maximum==y.maximum && x.repairing==y.repairing);
        CHECK(x.selling==y.selling && x.cargo==y.cargo && x.moving==y.moving);
        CHECK(x.x==y.x && x.y==y.y && x.targeting==y.targeting && !std::strcmp(x.mission,y.mission));
    }
    for (std::size_t i=0; i<a.shots.size(); ++i) {
        const auto& x=a.shots[i];
        const auto& y=b.shots[i];
        CHECK(x.x==y.x && x.y==y.y && x.altitude==y.altitude);
    }
}

void replay(State& state, int frames)
{
    Checkpoint save;
    CHECK(!save.load(state) && save.save() && state.frame==save.frame());
    std::vector<State> trace;
    // The terrain stays constant. Keep a copy of the live objects each tick.
    auto cells=std::move(state.cells);
    trace.push_back(state);
    while (frames-- && !state.finished()) {
        advance(state,1);
        trace.push_back(state);
    }
    CHECK(save.load(state) && state.cells.size()==cells.size());
    for (const auto& expected : trace) {
        if (expected.frame>save.frame()) advance(state,1);
        compare(state,expected);
    }
    std::printf("ra2: frame %d restored, %zu matching ticks\n",save.frame(),trace.size()-1);
}

void saves(State& state)
{
    Checkpoint empty;
    CHECK(!empty.save() && !empty.load(state));
    CHECK(open(state));
    build(state,barracks,13,19);
    CHECK(order(state,infantry) && order(state,infantry) && order(state,infantry));
    CHECK(order(state,workshop));
    advance(state,92);
    CHECK(Factories.Count()==2 && state.offers[int(infantry)].count==2);
    replay(state,400);
    CHECK(count(state,infantry)==3 && state.ready==workshop);
    CHECK(place(state,19,17));
    CHECK(order(state,vehicle) && order(state,vehicle));
    advance(state,160);
    replay(state,500);
    CHECK(count(state,vehicle)==2);

    CHECK(reset(state));
    build(state,Item::refinery,16,22);
    while (!state.cargo && state.frame<1400) advance(state,1);
    CHECK(state.cargo && state.ore<48);
    replay(state,800);
    CHECK(state.ore<44);
    CHECK(empty.save());
    close();
    clean();
    CHECK(open(state,true) && !empty.load(state) && !state.frame);
    advance(state,445);
    CHECK(Teams.Count() && Factories.Count());
    replay(state,1600);
    CHECK(state.result==Outcome::defeat && !empty.save());
    CHECK(reset(state));
    const int target=actor(state,yard,true).id;
    CHECK(attack(state,actor(state,vehicle).id,target));
    CHECK(attack(state,actor(state,infantry).id,target));
    while (state.shots.empty() && state.frame<180) advance(state,1);
    CHECK(!state.shots.empty());
    replay(state,400);
    CHECK(state.result==Outcome::victory);
    close();
    clean();
}
} // namespace

int main(int argc,char** argv)
{
    State state;
    Frame = 17;
    if (argc==2 && std::strcmp(argv[1],"--skirmish")==0) {
        battle(state);
        return 0;
    }
    if (argc==2 && std::strcmp(argv[1],"--save")==0) {
        saves(state);
        return 0;
    }
    CHECK(!reset(state) && !step(state) && !cancel(state,vehicle));
    CHECK(open(state) && !open(state));
    ra2::simulation::encounter::State other;
    CHECK(!ra2::simulation::encounter::open(other));
    CHECK(!ra2::simulation::encounter::step(other));
    ra2::simulation::encounter::close();
    construction(state);
    economy(state);
    pending_mission(state);
    parallel_orders(state);
    CHECK(order(state,vehicle) && order(state,vehicle) && order(state,infantry));
    advance(state,15);
    close(); // Outstanding orders and units still on the map.
    clean();
    CHECK(open(state) && order(state,workshop));
    advance(state,45);
    close();
    clean();
    CHECK(ra2::simulation::encounter::open_duel(other) && !open(state));
    close();
    CHECK(ra2::simulation::encounter::step(other));
    ra2::simulation::encounter::close();
    clean();
}
