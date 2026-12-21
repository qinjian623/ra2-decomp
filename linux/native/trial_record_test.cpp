// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_record.h"
#include "trial_sidebar.h"
#include "trial_flight.h"
#include "trial_naval.h"
#include "trial_engineer.h"
#include "trial_shields.h"
#include "base_mission_test.h"
#include "base_controls_test.h"
#include "engine_skirmish.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "scenario.h"
#include "_rules.h"
#include "rules.h"
#include "house.h"
#include "session.h"
#include "unit.h"
#include "aircraft.h"
#include "building.h"
#include "infantry.h"
#include "cell.h"
#include "tactical.h"
#include "event.h"
#include "goptions.h"
#include "queue.h"
#include <cstdio>
#include <cstdlib>

bool __fastcall Planning_Active();

namespace ra2::trial {
namespace {
bool click(const Coord& target)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(target, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y});
}

// Route through two cells and let the original command queue execute it.
// Frame 35 also exercises pausing while the planning key is still held.
bool route_orders()
{
    using events::push_key;
    if (Units.Count() != 2) return false;
    auto* unit = Units[0];
    const Cell here = unit->Get_Cell();
    auto follow = [] { return events::push_group(SDL_SCANCODE_F, SDL_SCANCODE_LCTRL, SDL_KMOD_LCTRL); };
    switch (Frame) {
    case 4: return push_key(SDL_SCANCODE_SPACE);
    case 6: return push_key(SDL_SCANCODE_N);
    case 8: return unit->IsSelected && push_key(SDL_SCANCODE_Z);
    case 10: return follow();
    case 13: return Map.Object_To_Follow() == unit && follow();
    case 14: return push_key(SDL_SCANCODE_T);
    case 16: case 45: {
        if (Map.Object_To_Follow() || !unit->IsSelected) return false;
        SDL_Event e{};
        e.type = Frame == 16 ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = SDL_SCANCODE_Q;
        e.key.down = Frame == 16;
        return SDL_PushEvent(&e);
    }
    case 23: return Planning_Active() && click(Cell(16, 18).As_Coord());
    case 34: return Planning_Active() && click(Cell(15, 18).As_Coord());
    case 40: return Planning_Active() && here.X == 19 && here.Y == 20 && !unit->NavCom;
    case 65: return !Planning_Active() && unit->Get_Mission() == MISSION_MOVE;
    case 145: return here.X == 16 && here.Y == 18;
    case 200: return here.X == 15 && here.Y == 18 && !unit->NavCom && push_key(SDL_SCANCODE_X);
    case 215: return unit->NavCom && push_key(SDL_SCANCODE_F12);
    }
    return Frame < 215;
}
}

bool Recording::exercise(bool paused, bool outcome, bool factory, bool battle, bool skirmish, bool field)
{
    using events::push_key;
    if (complete() || (outcome && !playback())) return push_key(SDL_SCANCODE_F12);
    if (factory && std::getenv("RA2_TRIAL_SIDEBAR") && (Frame == 10 || (Frame == 35 && pause_test == 2))) {
        const char* toggle = paused ? "Tip:ResumeGame" : "Tip:PauseGame";
        const char* left = playback() ? toggle : battle ? "Tip:HomeBase" : "Tip:BriefingButton";
        if (!ra2::factory::test_radar_tips(left, playback() ? "Tip:ExitGame" : toggle)) return false;
    }
    if (playback() && std::getenv("RA2_TEST_REPLAY_VIEW")) {
        auto pan = [] {
            auto target = TacticalMap->Get_Tactical_Position();
            const int left = target.X;
            target.X += 48;
            TacticalMap->Clamp_To_Tactical_Rect(target);
            return events::push_key(target.X == left ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT);
        };
        auto follows = [&] {
            const auto p = TacticalMap->Get_Tactical_Position();
            return camera.valid && !camera.detached && p.X == camera.x && p.Y == camera.y;
        };
        if (Frame == 9) return follows() && pan();
        if (Frame == 12) return camera.detached && push_key(SDL_SCANCODE_V);
        if (Frame == 17) return follows() && push_key(SDL_SCANCODE_M);
        if (Frame == 19) {
            const bool sidebar = std::getenv("RA2_TRIAL_SIDEBAR") != nullptr;
            return events::push_click(SDL_Point{VisibleRect.Width-84, sidebar ? 107 : 536});
        }
        if (Frame == 22) return camera.detached && push_key(SDL_SCANCODE_V);
        if (Frame == 24) return follows() && push_key(SDL_SCANCODE_M);
        if (Frame == 35 && paused) {
            if (pause_test == 1 && !camera.detached) return pan();
            if (pause_test == 2 && camera.detached) return push_key(SDL_SCANCODE_V);
            if (pause_test == 2 && !follows()) return false;
        }
    }
    if (Frame == 35) {
        switch (pause_test++) {
        case 0: return !paused && push_key(SDL_SCANCODE_SPACE);
        case 1: return paused && push_key(SDL_SCANCODE_R);
        case 2: return paused && push_key(SDL_SCANCODE_F9);
        case 3: return paused && push_key(SDL_SCANCODE_F10);
        case 4: return paused && push_key(playback() ? SDL_SCANCODE_MINUS : SDL_SCANCODE_SPACE);
        case 5: return paused && frames_per_second() < 60 && push_key(SDL_SCANCODE_EQUALS);
        case 6: return paused && push_key(SDL_SCANCODE_PERIOD);
        default: return false;
        }
    }
    if (playback()) {
        if (Frame == 36 && pause_test == 7) {
            ++pause_test;
            return paused && push_key(SDL_SCANCODE_SPACE);
        }
        // These orders must never reach the simulation while watching.
        if (Frame == 48 && std::getenv("RA2_TEST_REPLAY_EXIT")) {
            early_exit = true;
            return push_key(SDL_SCANCODE_ESCAPE);
        }
        if (Frame == 8) return push_key(SDL_SCANCODE_2);
        if (Frame == 15) return events::push_click(SDL_Point{344, 299});
        return Session.Type == GAME_IPX || Frame < 7000;
    }
    if (!factory && !skirmish && std::getenv("RA2_TEST_PLANNING")) return route_orders();
    if (factory) {
        using namespace ra2::factory;
        if (battle && !field && Session.Options.MCVRedeploy && Session.MaxPlayers == 2)
            return Frame == 230 ? push_key(SDL_SCANCODE_F12) : move_yard();
        if (engineers() && battle && !field && Session.MaxPlayers == 2 &&
            !Session.Options.UnitCount && !Rule->Shroud) return capture_orders();
        if (engineers() && !battle) return engineer_orders() && (Frame != engineer_end || push_key(SDL_SCANCODE_F12));
        if (!battle && shield().enabled()) {
            auto* hub = Map[Cell(16, 18)].Cell_Building();
            if (Frame == 4) return push_key(SDL_SCANCODE_6);
            if (state().ready == Item::power) return click(Map[Cell(15, 15)].Center_Coord());
            if (Frame == 350) return shield().ready && push_key(SDL_SCANCODE_F);
            if (Frame == 355) return shield().targeting && hub && click(hub->Center_Coord());
            if (Frame == 380) return hub && hub->IsIronCurtained() && state().supply == 0;
            if (Frame == 560) return hub && !hub->IsIronCurtained() && state().supply == 300 && push_key(SDL_SCANCODE_F12);
            return Frame < 560;
        }
        if (naval() && !battle) {
            if (Frame == 1050) return !state().aboard && state().landed && push_key(SDL_SCANCODE_F12);
            return Frame < 1050 && launch_test_boat();
        }
        if (naval() && battle && field && landing_battle()) {
            if (Frame == 4) return push_key(SDL_SCANCODE_D);
            return Frame == 1700 ? push_key(SDL_SCANCODE_F12) : Frame < 1700;
        }
        if (naval() && battle && !field && !flight() && !engineers() && !Session.Options.UnitCount)
            return launch_test_fleet();
        if (flight() && battle && !Session.Options.UnitCount) {
            if (Frame == 510) return push_key(SDL_SCANCODE_F12);
            return Frame < 510 && launch_test_aircraft();
        }
        if (flight() && !battle) {
            auto* target = Map[Cell(23, 21)].Cell_Building();
            if (Frame == 4) return push_key(SDL_SCANCODE_8);
            auto s = state();
            if (s.ready == Item::pad) return click(Map[Cell(13, 19)].Center_Coord());
            if (Frame == 120) return s.offers[int(Item::pad)].deployed && push_key(SDL_SCANCODE_9);
            if (Frame == 240) return s.offers[int(Item::aircraft)].deployed == 2 && click(Aircraft[1]->PositionCoord);
            if (Frame == 245) return Aircraft[1]->IsSelected && target && click(target->Center_Coord());
            if (Frame == 275) return Aircraft[1]->In_Air();
            if (Frame == 500) return !target && push_key(SDL_SCANCODE_F12);
            return Frame < 500;
        }
        if (Frame == 4) return push_key(battle ? SDL_SCANCODE_D : SDL_SCANCODE_1);
        if (battle && Frame == 55) return base().deployed && push_key(SDL_SCANCODE_1);
        auto s = state();
        if (s.ready == Item::barracks)
            return battle ? click_open_site(base()) : click(Map[Cell(13, 19)].Center_Coord());
        if (Frame == 205) return s.offers[int(Item::barracks)].deployed && push_key(SDL_SCANCODE_3);
        if (Frame == 330 && battle) return push_key(SDL_SCANCODE_A);
        if (Frame == 331 && battle && Session.Options.UnitCount)
            return CurrentObject.Count() >= Session.Options.UnitCount;
        if (Frame == 350 && battle) return push_key(SDL_SCANCODE_END);
        if (battle && !field && Session.Options.UnitCount) {
            if (Frame == 356) return attack_keys(true) && click(Scen->Get_Waypoint_Coord(trial::start_point(1)));
            if (Frame == 357) return attack_keys(false);
            if (Frame == 362) return attack_move_active();
        }
        if (Frame == 380 && battle) return push_key(SDL_SCANCODE_HOME);
        if (Frame == 510) return s.offers[int(Item::infantry)].deployed && push_key(SDL_SCANCODE_F12);
    } else {
        if (Frame == 4) return Units.Count() == 2 && click(Units[0]->PositionCoord);
        if (skirmish) {
            if (field && Frame == 9) return push_key(SDL_SCANCODE_END);
            if (Frame == (field ? 14 : 10)) return Units[0]->IsSelected && click(Units[1]->PositionCoord);
            if (Frame == 47) return push_key(SDL_SCANCODE_HOME);
        } else {
            if (Frame == 10) return Units[0]->IsSelected && click(Map[Cell(16, 18)].Center_Coord());
            if (Frame == 150) return click(Units[0]->PositionCoord);
            if (Frame == 160) return click(Units[1]->PositionCoord);
            if (Frame == 300) return Units.Count() == 1 && push_key(SDL_SCANCODE_F12);
        }
    }
    return Frame < 6000;
}

void Recording::trace() const
{
    Point2D p = TacticalMap->Get_Tactical_Position();
    auto random = Scen->RandomNumber;
    std::printf("step %d %d view %d %d rng %d flags %d %d result %d %d selected", ticks, Frame, p.X, p.Y,
                int(random()), int(Scen->LocalFlags[10].Value), int(Scen->GlobalFlags[12].Value),
                int(PlayerWins), int(PlayerLoses));
    for (int i = 0; i < CurrentObject.Count(); ++i)
        std::printf(" %d", TargetClass(CurrentObject[i]).Encode());
    for (int i = 0; i < Houses.Count(); ++i)
        std::printf(" cash %d", int(Houses[i]->Available_Money()));
    auto trace_objects = [](const auto& items) {
        for (int i = 0; i < items.Count(); ++i) {
            const auto& u = *items[i];
            const auto& t = u.PositionCoord;
            std::printf(" %d.%d.%d.%d.%d.%d.%d.%d", int(u.Fetch_RTTI()), u.House->HeapID, t.X, t.Y, t.Z,
                        u.Strength, int(u.Get_Mission()), int(u.IsInLimbo));
        }
    };
    trace_objects(Buildings);
    trace_objects(Units);
    trace_objects(Infantry);
    trace_objects(Aircraft);
    if (auto s = factory::shield(); s.enabled()) {
        std::printf(" shield %d %d %d", int(s.ready), s.recharge, s.blackout);
        for (int i = 0; i < Buildings.Count(); ++i)
            std::printf(" %d", Buildings[i]->IronCurtainTimer.Value());
    }
    if (Session.Type == GAME_SKIRMISH) std::printf(" side %d", Session.PrefColor);
    if (Session.Type == GAME_IPX || Session.Type == GAME_NULL_MODEM) std::printf(" speed %d", Options.GameSpeed);
    std::printf(" bytes %d\n", position);
}
} // namespace ra2::trial
