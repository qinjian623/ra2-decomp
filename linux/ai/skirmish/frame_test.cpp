// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the installed battle's frame and view code with the generated
// two-player test map. No installed game files or policy are required.
#include "peers.h"
#include "view.h"
#include <cstdio>
#include <iostream>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "event.h"
#include "house.h"
#include "queue.h"
#include "scenario.h"
#include "unit.h"
#include "unittype.h"

extern bool (*TrialLocalOrders)();

namespace {
void snapshot(const char* stage)
{
    ra2::bot::refresh_view();
    std::cout << "\n@view " << stage << ' ';
    ra2::bot::write_view(std::cout, true);
    std::cout << std::endl;
}
}

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "frame:%d: %s\n", __LINE__, #expr); return 1; } } while (false)

int test_skirmish_frame()
{
    using namespace ra2::bot;
    CHECK(Scen->Special.IsFogOfWar && PlayerPtr == Houses[0]);
    bool running;
    for (int i = 0; Scen->IsInputLocked && i < 60; ++i)
        CHECK(battle_frame(-1, 1, running) && running && !TrialLocalOrders);
    CHECK(!Scen->IsInputLocked);
    UnitClass *captured = nullptr, *other = nullptr;
    for (int i = 0; i < Units.Count(); ++i) {
        auto* unit = Units[i];
        if (unit->House != PlayerPtr || unit->Class->DeploysInto) continue;
        if (!captured) captured = unit;
        else { other = unit; break; }
    }
    CHECK(captured && other);
    reset_view();

    // Use distinct destinations so group movement cannot redirect either
    // vehicle. Only the second order should become stale before Queue_AI.
    TargetClass none, destination(Scen->Get_Waypoint_Cell(1)), home(Scen->Get_Waypoint_Cell(0));
    CHECK(OutList.Count == 0);
    CHECK(Queue_Mission(TargetClass(other), MISSION_MOVE, none, destination));
    CHECK(Queue_Mission(TargetClass(captured), MISSION_MOVE, none, home));
    CHECK(captured->Captured(Houses[1], false));
    CHECK(OutList.Count == 2 && OutList[1].ID == PlayerPtr->HeapID &&
          OutList[1].Type == EventClass::MEGAMISSION && OutList[1].Data.MegaMission.Whom.As_Techno() == captured);
    CHECK(battle_frame(-1, 1, running) && running && !TrialLocalOrders);
    CHECK(captured->House == Houses[1] && captured->CurrentMission != MISSION_MOVE &&
          captured->MissionQueue != MISSION_MOVE && !captured->NavCom);
    CHECK(other->House == PlayerPtr && other->NavCom == destination.As_Abstract());

    // A firing vehicle is still disguised during the temporary reveal.
    auto& cell = Map[captured->Center_Coord().As_Cell()];
    CHECK(!cell.IsFogged && captured->IsDiscoveredByPlayer);
    snapshot("plain");
    captured->Disguise_As_Type(captured->Class);
    CHECK(captured->IsDisguisedAs(PlayerPtr));
    snapshot("hidden");
    captured->DisguiseBlinkTimer = 15;
    CHECK(captured->IsClearlyVisibleTo(PlayerPtr) && captured->IsDisguisedAs(PlayerPtr));
    snapshot("revealed");
    cell.IsFogged = true;
    snapshot("fog");
    cell.IsFogged = false;
    snapshot("visible-again");
    captured->DisguiseBlinkTimer = 0;
    snapshot("expired");
    return 0;
}
