// SPDX-License-Identifier: GPL-3.0-or-later
#include "replay.h"
#include "game_save.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace ra2::simulation::production;
#define CHECK(e) do { if (!(e)) { \
    std::fprintf(stderr, "replay:%d: %s\n", __LINE__, #e); \
    std::abort(); } } while (false)
void advance(State& s, int frames)
{
    while (frames-- && !s.finished()) CHECK(step(s));
}

int id(const State& s, Item type, bool enemy = false)
{
    for (const auto& unit : s.actors)
        if (unit.item == type && unit.enemy == enemy) return unit.id;
    return -1;
}

void snapshot(const State& s)
{
    std::printf("F %d %d %d %d %d %d %d %d %d\n", s.frame, s.credits, s.supply, s.drain,
                s.ore, s.cargo, int(s.result), s.squads, int(s.ready));
    for (const auto& p : s.offers)
        std::printf("P %d %d %d %d\n", int(p.phase), p.cost, p.count, p.percent);
    for (const auto& d : s.deposits) std::printf("D %d %d %d\n", d.x, d.y, d.amount);
    for (const auto& a : s.actors)
        std::printf("A %d %d %d %d %a %a %d %d %d %d %d %d %d %s\n",a.id,a.enemy,int(a.item),
                    a.index,a.x,a.y,a.health,a.maximum,a.moving,a.repairing,a.selling,a.cargo,a.targeting,a.mission);
    for (const auto& a : s.actors)
        if (a.group) std::printf("G %d %d\n",a.id,a.group);
    for (const auto& p : s.shots) std::printf("S %a %a %a\n",p.x,p.y,p.altitude);
}

void play(State& s, Replay& replay)
{
    if (s.result==Outcome::running) {
        int vehicle = id(s, Item::vehicle);
        int infantry = id(s, Item::infantry);
        int target = id(s, Item::yard, true);
        CHECK(!replay.assign(s,0,{vehicle}) && !replay.assign(s,7,{vehicle}));
        CHECK(!replay.assign(s,2,{}) && !replay.assign(s,1,{target}));
        CHECK(!replay.assign(s,2,{vehicle,vehicle}));
        CHECK(!replay.assign(s,2,{vehicle,id(s, Item::yard)}));
        CHECK(replay.assign(s,1,{vehicle}));
        CHECK(replay.assign(s,2,{vehicle,infantry}));
        for (const auto& a : s.actors) CHECK(a.group == (a.id==vehicle || a.id==infantry ? 2 : 0));
        CHECK(replay.issue(s, Action::guard, vehicle));
        advance(s,1);
        CHECK(replay.issue(s, Action::stop, vehicle));
        advance(s,1);
        CHECK(replay.issue(s, Action::attack, vehicle, target));
        CHECK(replay.issue(s, Action::attack, id(s, Item::infantry), target));
        while (s.shots.empty() && s.frame < 210) advance(s,1);
        CHECK(!s.shots.empty() && !s.finished());
        return;
    }

    CHECK(replay.issue(s, Action::repair, Item::yard));
    CHECK(replay.issue(s, Action::order, Item::barracks));
    CHECK(!replay.issue(s, Action::order, Item::workshop));
    advance(s,130);
    CHECK(replay.issue(s, Action::place, 0,13,19));
    CHECK(replay.issue(s, Action::order, Item::workshop));
    CHECK(replay.issue(s, Action::order, Item::infantry));
    advance(s,240);
    CHECK(replay.issue(s, Action::place, 0,19,17));
    CHECK(replay.issue(s, Action::order, Item::vehicle));
    CHECK(replay.issue(s, Action::order, Item::vehicle));
    advance(s,30);
    CHECK(replay.issue(s, Action::suspend, Item::vehicle));
    advance(s,60);
    CHECK(replay.issue(s, Action::order, Item::vehicle));
    CHECK(replay.issue(s, Action::cancel, Item::vehicle));
    CHECK(replay.assign(s,6,{id(s,Item::infantry)}));
    CHECK(replay.issue(s, Action::move, id(s, Item::infantry),16,23));
    CHECK(replay.issue(s, Action::order, Item::infantry));
    advance(s,31);
}

void economy(State& s, Replay& replay)
{
    CHECK(replay.issue(s, Action::order, Item::refinery));
    advance(s,320);
    CHECK(replay.issue(s, Action::place, 0,16,22));
    CHECK(replay.issue(s, Action::order, Item::power));
    advance(s,140);
    CHECK(replay.issue(s, Action::place, 0,14,16));
    advance(s,70);
    CHECK(replay.issue(s, Action::sell, Item::power));
    advance(s,30);
    CHECK(replay.assign(s,4,{id(s,Item::harvester)}));
    CHECK(replay.issue(s, Action::harvest));
    advance(s,100);
    CHECK(s.ore < 48);
}
} // namespace

int main(int argc, char** argv)
{
    using namespace ra2::simulation::production;
    CHECK(argc==3);
    const std::string action = argv[1], mode = argv[2];
    const bool battle = mode=="skirmish";
    State state;
    CHECK(open(state,battle));
    Replay replay;

    if (action=="write") {
        if (mode=="economy") economy(state,replay);
        else play(state,replay);
        // F9 discards player orders entered after F5.
        Checkpoint quick;
        CHECK(quick.save());
        Replay old = replay;
        advance(state,1);
        if (battle) CHECK(replay.issue(state,Action::stop,id(state,Item::vehicle)));
        else CHECK(replay.issue(state,Action::order,Item::power) ||
                   replay.issue(state,Action::order,Item::barracks));
        CHECK(quick.load(state));
        replay = old;
        CHECK(replay.save(state)==ReplayResult::ok);
    } else if (action=="read" || action=="resume") {
        CHECK(replay.load(state)==ReplayResult::ok);
        if (action=="resume") {
            CHECK(replay.issue(state, Action::order, Item::infantry));
            advance(state,90);
            CHECK(replay.save(state)==ReplayResult::ok);
        } else CHECK(replay.save(state)==ReplayResult::read_only);
    } else {
        CHECK(replay.issue(state,Action::repair,Item::yard));
        advance(state,28);
        if (action=="cancel") {
            CHECK(replay.load(state,[](int, int) { return false; })==ReplayResult::cancelled);
        } else if (action=="missing") {
            CHECK(replay.load(state)==ReplayResult::missing);
        } else if (action=="incompatible") {
            CHECK(replay.load(state)==ReplayResult::incompatible);
        } else CHECK(action=="control");
        CHECK(replay.save(state)==ReplayResult::read_only);
        CHECK(state.frame==28 && state.actors.front().health > 320);
    }
    snapshot(state);
    for (int i=0; i<1200 && !state.finished(); ++i) {
        CHECK(step(state));
        snapshot(state);
    }
    if (battle && (action=="write" || action=="read")) CHECK(state.result==Outcome::victory);
    close();
}
