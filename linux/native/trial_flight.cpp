// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_flight.h"
#include "production_mission_test.h"
#include "trial_sidebar.h"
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
#include "scenario.h"
#include "session.h"
#include <cstdlib>
#include <cstdio>
#include "aircraft.h"
#include "airctype.h"
#include "building.h"
#include "cell.h"
#include "tactical.h"
#include "house.h"

namespace ra2::factory {
namespace {
bool click(const Coord& coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(coord, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y}, button);
}
}

#ifdef RA2_TEST_AUDIO
int aircraft_volume(AircraftClass* aircraft);
#endif

bool launch_test_aircraft()
{
    using events::push_key;
    if (Frame == 4) return push_key(SDL_SCANCODE_D);
    if (Frame == 55) return base().deployed && push_key(SDL_SCANCODE_8);
    auto s = state();
    if (s.ready == Item::pad) return click_open_site(base());
    if (Frame == 170) return s.offers[int(Item::pad)].deployed && push_key(SDL_SCANCODE_9);
    if (Frame == 320) return s.offers[int(Item::aircraft)].deployed && push_key(SDL_SCANCODE_A);
    if (Frame == 335) return push_key(SDL_SCANCODE_END);
    if (Frame == 345) return click(Scen->Get_Waypoint_Coord(trial::start_point(1)));
    if (Frame == 390) {
        for (int i = 0; i < Aircraft.Count(); ++i)
            if (Aircraft[i]->House == PlayerPtr && Aircraft[i]->In_Air()) return true;
        return false;
    }
    return true;
}

// Build with the same orders as a player. The other house builds, recruits
// and commands aircraft entirely through the engine's skirmish AI.
bool AirBattleExercise::input(bool paused, int saved, const char* outcome)
{
    using events::push_key;
    if (outcome || Frame > 2300) {
        std::fprintf(stderr, "ra2: flight test at frame %d, attack %d, damage %d, AI strike %d, interception %d, mining %d, delivery %d\n",
                     Frame, attacked, damaged, ai_attacked, intercepted, mined, paid);
        return false;
    }
    const auto s = state();
    const auto& pad = s.offers[int(Item::pad)];
    const auto& kite = s.offers[int(Item::aircraft)];
    AircraftClass* scout = nullptr;
    for (int i = 0; i < Aircraft.Count(); ++i) {
        auto* air = Aircraft[i];
        if (air->IsInLimbo || air->Strength <= 0) continue;
        if (air->House == PlayerPtr) scout = air;
        // A hovering aircraft can keep firing from one position. The
        // engine sets IsToSpendAmmo on FIRE_OK and debits it when moving on.
        else if (!PlayerPtr->Is_Ally(air->House) && air->In_Air()) {
            // Ammunition can be debited on the way home after the target is gone.
            const bool engaging = air->Get_Mission() == MISSION_ATTACK && air->TarCom;
            ai_attacked |= (engaging && air->IsToSpendAmmo) || air->Ammo < air->Class->MaxAmmo;
            // Starting guards can intercept a strike before the aircraft
            // fires. Require a real attack order and damage in flight.
            intercepted |= Session.Options.UnitCount && engaging && air->Strength < air->Class->MaxStrength;
        }
    }
    if (kite.deployed) {
        mined |= s.cargo > 0;
        if (mined && s.credits > previous_credits && !s.cargo) paid = true;
        previous_credits = s.credits;
    }
    const auto home = Scen->Get_Waypoint_Coord(trial::start_point(0)).As_Cell();
    int opponent = 1;
    while (opponent < Session.MaxPlayers && PlayerPtr->Is_Ally(Houses[opponent])) ++opponent;
    if (opponent >= Session.MaxPlayers) return false;
    const auto enemy = Scen->Get_Waypoint_Coord(trial::start_point(opponent));
    const auto view_enemy = [opponent] {
        if (!push_key(SDL_SCANCODE_END)) return false;
        for (int slot = 1; slot < opponent; ++slot) if (!push_key(SDL_SCANCODE_TAB)) return false;
        return true;
    };
    // Cover the ore patch on the built-in map before the first delivery.
    // With starting armies the opponent can raid it before the pad is ready.
    if (Session.Options.UnitCount && stage == 2) {
        switch (Frame) {
        case 60: return push_key(SDL_SCANCODE_A);
        case 63: return attack_keys(true) && click(Map[Cell(home.X+6,home.Y+6)].Center_Coord());
        case 65: return attack_keys(false);
        case 67: return click(Scen->Get_Waypoint_Coord(trial::start_point(0)),SDL_BUTTON_RIGHT);
        }
    }
    auto* yard = Map[enemy].Cell_Building();
    switch (stage) {
    case 0: if (Frame == 4) {
        ++stage;
        return base().mobile && base(true).mobile && base().troops == Session.Options.UnitCount &&
               kite.phase == Phase::locked && push_key(SDL_SCANCODE_D);
    } break;
    case 1: if (Frame == 45) {
        ++stage;
        return base().deployed && push_key(SDL_SCANCODE_5);
    } break;
    case 2: if (s.ready == Item::refinery) {
        ++stage;
        const Cell site(home.X - 1, home.Y + 3);
        if (!can_place(site.X, site.Y)) return click_open_site(base());
        return click(Map[site].Center_Coord());
    } break;
    case 3: if (s.offers[int(Item::refinery)].deployed) {
        ++stage;
        return push_key(SDL_SCANCODE_8);
    } break;
    case 4: if (s.ready == Item::pad) {
        ++stage;
        const Cell site(home.X - 3, home.Y);
        if (!can_place(site.X, site.Y)) return click_open_site(base());
        return click(Map[site].Center_Coord());
    } break;
    case 5: if (pad.deployed && kite.phase == Phase::available) {
        ++stage;
        // Repeated orders in one frame must respect the single docking slot.
        return push_key(SDL_SCANCODE_9) && push_key(SDL_SCANCODE_9);
    } break;
    case 6:
        if (kite.count > 1) return false;
        if (!scout || Frame < 415) return true;
#ifdef RA2_TEST_AUDIO
        if (std::getenv("RA2_TEST_AIR_AUDIO") && aircraft_volume(scout)) return false;
#endif
        ++stage;
        // A also selects the starting guards. Leave them at home and send
        // just the aircraft to the enemy yard. Guards may already be in combat.
        if (kite.deployed != 1 || kite.phase != Phase::locked) return false;
        if (Session.Options.UnitCount) return click(scout->PositionCoord);
        return base().troops == 1 && push_key(SDL_SCANCODE_A);
    case 7: if (scout && scout->IsSelected) {
        ++stage;
        return view_enemy();
    } break;
    case 8: if (Frame >= 445) {
        ++stage;
        return scout && scout->IsSelected && click(enemy);
    } break;
    case 9: if (scout && scout->In_Air() && scout->HeightAGL == 400) {
        ++stage;
        x = scout->PositionCoord.X;
        y = scout->PositionCoord.Y;
        z = scout->PositionCoord.Z;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 10: if (saved >= 0 && Frame == saved + 12) {
        ++stage;
        return scout && scout->PositionCoord.X != x && push_key(SDL_SCANCODE_F9);
    } break;
    case 11:
        ++stage;
        return paused && saved == Frame && scout && scout->PositionCoord == Coord(x, y, z) &&
               scout->IsSelected && push_key(SDL_SCANCODE_SPACE);
    case 12:
        ++stage;
        return view_enemy();
    case 13:
        // A move into the shroud must uncover the yard before issuing the attack.
        if (yard && yard->IsDiscoveredByPlayer && !Map.Is_Shrouded(yard->Center_Coord()) &&
            (!Scen->Special.IsFogOfWar || !Map.Is_Fogged(yard->Center_Coord()))) {
            ++stage;
            return scout && scout->IsSelected && click(yard->Center_Coord());
        }
        break;
    case 14:
        attacked |= scout && scout->In_Air() && scout->Get_Mission() == MISSION_ATTACK && scout->TarCom == yard && yard;
        damaged |= attacked && (!yard || yard->Strength < 400);
        if (damaged && (ai_attacked || intercepted) && paid) {
            if (!ai_attacked) std::puts("ra2: starting guards hit an attacking aircraft before it fired");
            ++stage;
            return push_key(SDL_SCANCODE_R);
        }
        break;
    case 15:
        if (Frame == 4) {
            ++stage;
            return base().mobile && base(true).mobile && !Aircraft.Count() && push_key(SDL_SCANCODE_F12);
        }
        break;
    }
    return true;
}

bool FlightExercise::input(bool paused, int saved, bool engine_sidebar)
{
    using events::push_key;
    const auto s = state();
    const auto& pad = s.offers[int(Item::pad)];
    const auto& kite = s.offers[int(Item::aircraft)];
    const Cell goal(14, 17), site(13, 19);
    auto* target = Map[Cell(23, 21)].Cell_Building();
    if (Frame > 1150 || !Aircraft.Count()) return false;
    auto* scout = Aircraft[0];
    auto* built = kite.deployed > 1 ? Aircraft[1] : nullptr;
    // Assign and recall two teams while confirming the same plain numbers
    // still place orders later on. Only unmodified keys reach the panel.
    // GadgetClass::Input takes one event per frame. Each chord sends four
    // events (including releases), and the right click sends two more.
    constexpr int first_group = 8, group_frames = 12;
    constexpr int after_groups = first_group + 2 * group_frames;
    if (stage == 1 && Frame >= first_group && Frame < after_groups) {
        const bool first = Frame < first_group + group_frames;
        const auto key = first ? SDL_SCANCODE_8 : SDL_SCANCODE_9;
        switch ((Frame - first_group) % group_frames) {
        case 0: return scout->IsSelected && events::push_group(key, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL);
        case 4: return scout->Group == (first ? 7 : 8) && click(scout->PositionCoord, SDL_BUTTON_RIGHT);
        case 7: return !CurrentObject.Count() && events::push_group(key, SDL_SCANCODE_LALT, SDL_KMOD_ALT);
        }
    }
    switch (stage) {
    case 0:
        if (Frame == 4) {
            ++stage;
            return scout->House == PlayerPtr && !scout->HeightAGL && kite.deployed == 1 &&
                   kite.phase == Phase::locked && target && click(scout->PositionCoord);
        }
        break;
    case 1:
        if (Frame == after_groups) {
            ++stage;
            return scout->IsSelected && pad.phase == Phase::available && click(Map[goal].Center_Coord());
        }
        break;
    case 2:
        if (scout->In_Air() && scout->HeightAGL == 400 && scout->Get_Cell() != Cell(19, 20)) {
            x = scout->PositionCoord.X;
            y = scout->PositionCoord.Y;
            z = scout->PositionCoord.Z;
            ++stage;
            return push_key(SDL_SCANCODE_F5);
        }
        break;
    case 3:
        if (saved >= 0 && Frame == saved + 12) {
            ++stage;
            return scout->PositionCoord.X != x && push_key(SDL_SCANCODE_F9);
        }
        break;
    case 4:
        ++stage;
        return paused && Frame == saved && scout->In_Air() && scout->PositionCoord == Coord(x, y, z) &&
               push_key(SDL_SCANCODE_SPACE);
    case 5:
        if (scout->Get_Cell() == goal && !scout->HeightAGL) {
            ++stage;
            return push_key(SDL_SCANCODE_8);
        }
        break;
    case 6:
        if (s.ready == Item::pad) {
            ++stage;
            return click(Map[site].Center_Coord());
        }
        break;
    case 7:
        if (pad.deployed && kite.phase == Phase::available) {
            if (engine_sidebar) return select_icon_order(Item::aircraft, stage);
            ++stage;
            // The last row must be clickable without covering the status line.
            return events::push_click(SDL_Point{VisibleRect.Width - 100, 420});
        }
        break;
    case 8:
        if (kite.phase == Phase::working && kite.percent > 0) {
            ++stage;
            return push_key(SDL_SCANCODE_P);
        }
        break;
    case 9:
        if (kite.phase == Phase::paused) {
            ++stage;
            return push_key(SDL_SCANCODE_9);
        }
        break;
    case 10:
        // Wait for the newly placed aircraft to be rendered and selectable.
        if (built && produced < 0) produced = Frame;
        if (built && Frame >= produced + 4) {
            ++stage;
            return built->House == PlayerPtr && !built->HeightAGL && click(built->PositionCoord);
        }
        break;
    case 11:
        if (Frame > produced + 12) return false;
        if (built && built->IsSelected) {
            ++stage;
            return target && click(target->Center_Coord());
        }
        break;
    case 12:
        if (built && built->In_Air() && target && target->Strength < 400) ++stage;
        break;
    case 13:
        if (!target && built && !built->HeightAGL) {
            ++stage;
            auto* dock = Map[site].Cell_Building();
            return dock && built->Get_Cell() == dock->Docking_Coord(built).As_Cell() && built->Ammo < built->Class->MaxAmmo;
        }
        break;
    case 14:
        if (built && built->Ammo == built->Class->MaxAmmo) {
            ++stage;
            return push_key(SDL_SCANCODE_R);
        }
        break;
    case 15:
        ++stage;
        return target && target->Strength == 400 && !pad.deployed && kite.deployed == 1 &&
               scout->Get_Cell() == Cell(19, 20) && push_key(SDL_SCANCODE_F12);
    default: return false;
    }
    return true;
}
}
