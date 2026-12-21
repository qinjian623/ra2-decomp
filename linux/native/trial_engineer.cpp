// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_engineer.h"
#include "production_mission_test.h"
#include "base_controls_test.h"
#include "base_mission_test.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "building.h"
#include "builtype.h"
#include "cell.h"
#include "tactical.h"
#include "house.h"
#include "infantry.h"
#include "infatype.h"
#include "unit.h"
#include "unittype.h"
#include "session.h"
#include <cstring>
#include <cstdio>

namespace ra2::factory {
namespace {
const Cell power(13, 15), workshop(19, 17), neutral(16, 22);

bool click(const Coord& coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(coord, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y}, button);
}

InfantryClass* engineer()
{
    for (int i = 0; i < Infantry.Count(); ++i) {
        auto* u = Infantry[i];
        if (u->House == PlayerPtr && !u->IsInLimbo && u->Class->IsEngineer) return u;
    }
    return nullptr;
}
}

const char* bridge_order_hint()
{
    if (!Session.Options.BridgeDestruction || CurrentObject.Count() != 1) return nullptr;
    auto* selected = CurrentObject[0];
    if (selected->Fetch_RTTI() == RTTI_INFANTRY) {
        const auto* unit = static_cast<InfantryClass*>(selected);
        if (unit->House == PlayerPtr && unit->Class->IsEngineer) return "CLICK HUT TO FIX BRIDGE";
    } else if (selected->Fetch_RTTI() == RTTI_UNIT) {
        const auto* unit = static_cast<UnitClass*>(selected);
        if (unit->House == PlayerPtr && !std::strcmp(unit->Class->Name(), "Probe")) return "CTRL + CLICK BRIDGE";
    }
    return nullptr;
}

EngineerSites engineer_sites()
{
    EngineerSites sites;
    auto* home = Map[power].Cell_Building();
    auto* shop = Map[workshop].Cell_Building();
    auto* other = Map[neutral].Cell_Building();
    sites.lost = !home || !shop || !other;
    if (home) sites.health = home->Strength;
    sites.workshop = shop && shop->House == PlayerPtr;
    sites.plant = other && other->House == PlayerPtr;
    return sites;
}

const char* EngineerSites::hint(const State& s) const
{
    if (lost) return "SITE LOST / R RETRY";
    if (health == 400 && workshop && plant) return "ALL SECURE / R RETRY";
    if (!s.offers[int(Item::barracks)].deployed) return "1 BUILD BARRACKS";
    const auto& offer = s.offers[int(Item::engineer)];
    if (!offer.deployed) return offer.count ? "TRAINING ENGINEER" : "8 TRAIN ENGINEER";
    for (int i = 0; i < CurrentObject.Count(); ++i)
        if (CurrentObject[i]->Fetch_RTTI() == RTTI_INFANTRY &&
            static_cast<InfantryClass*>(CurrentObject[i])->Class->IsEngineer) {
            if (health < 400) return "FIX THE RED PLANT";
            return workshop ? "TAKE BROWN PLANT" : "TAKE BLUE WORKSHOP";
        }
    return "SELECT THE ENGINEER";
}

bool engineer_orders()
{
    using events::push_key;
    if (Frame > engineer_end) return false;
    const auto s = state();
    const auto& tech = s.offers[int(Item::engineer)];
    const auto& soldier = s.offers[int(Item::infantry)];
    const auto& car = s.offers[int(Item::vehicle)];
    const auto sites = engineer_sites();
    if (sites.lost) return false;
    if (s.ready == Item::barracks) return click(Cell(13, 19).As_Coord());
    auto* u = engineer();
    const auto enter = [&](Cell tile, ActionType expected) {
        auto* b = Map[tile].Cell_Building();
        return u && u->IsSelected && u->What_Action(b) == expected && click(b->Center_Coord());
    };
    switch (Frame) {
    case 4:
        return sites.health == 200 && !sites.workshop && !sites.plant && tech.phase == Phase::locked &&
               car.phase == Phase::locked && push_key(SDL_SCANCODE_1);
    case 80: return tech.phase == Phase::available && push_key(SDL_SCANCODE_8);
    case 86: return tech.phase == Phase::working && push_key(SDL_SCANCODE_P);
    case 92: return tech.phase == Phase::paused && push_key(SDL_SCANCODE_8);
    case 98: return tech.phase == Phase::working && push_key(SDL_SCANCODE_3);
    case 106: return soldier.phase == Phase::queued && push_key(SDL_SCANCODE_C);
    case 165: return u && !soldier.count && !soldier.deployed && click(u->PositionCoord);
    case 172: return enter(power, ACTION_GREPAIR);
    case 365: return !u && sites.health == 400 && s.credits == 14720 && push_key(SDL_SCANCODE_8);
    case 445: return u && click(u->PositionCoord);
    case 450: return u && u->IsSelected && events::push_group(SDL_SCANCODE_8, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL);
    case 455: return u && u->Group == 7 && click(u->PositionCoord, SDL_BUTTON_RIGHT);
    case 460: return !CurrentObject.Count() && events::push_group(SDL_SCANCODE_8, SDL_SCANCODE_LALT, SDL_KMOD_ALT);
    case 465: return u && u->What_Action(Map[power].Cell_Building()) == ACTION_NO_GREPAIR &&
                     enter(workshop, ACTION_CAPTURE);
    case engineer_save:
        return u && u->IsSelected && u->Get_Mission() == MISSION_CAPTURE && !sites.workshop;
    case 710: return !u && sites.workshop && car.phase == Phase::available &&
                     push_key(SDL_SCANCODE_4) && push_key(SDL_SCANCODE_8);
    case 805: return u && click(u->PositionCoord);
    case 812: return enter(neutral, ACTION_CAPTURE);
    case engineer_end:
        return !u && sites.workshop && sites.plant && sites.health == 400 && car.deployed == 1 &&
               s.credits == 14280 && s.supply == 400;
    }
    return true;
}

// Send the first engineer to the other player's construction yard on the
// generated field. All training and movement run through the normal controls.
bool capture_orders(int* network_ready)
{
    using events::push_key;
    const auto s = state();
    const auto& tech = s.offers[int(Item::engineer)];
    if (s.ready == Item::barracks) return click_open_site(base());
    auto* u = engineer();
    switch (Frame) {
    case 4: return tech.phase == Phase::locked && push_key(SDL_SCANCODE_D);
    case 46: return base().deployed && push_key(SDL_SCANCODE_1);
    case 147: return tech.phase == Phase::available && push_key(flight() ? SDL_SCANCODE_0 : SDL_SCANCODE_8);
    case capture_save: return u && u->Get_Mission() == MISSION_CAPTURE;
    }
    // IPX orders take effect after the agreed input delay. Wait for the
    // engineer to walk out of the barracks before trying to select it.
    if (network_ready && !*network_ready) {
        if (u && u->CanBeSelectedNow()) *network_ready = Frame + 8;
        else return Frame < capture_save - 35;
    }
    switch (Frame - (network_ready ? *network_ready : 220)) {
    case 0: return u && click(u->PositionCoord);
    case 4: return u && u->IsSelected && push_key(SDL_SCANCODE_A);
    case 8: return u && !u->IsSelected && click(u->PositionCoord);
    case 12: return u && u->IsSelected && push_key(SDL_SCANCODE_END);
    case 17:
        for (int i = 0; i < Buildings.Count(); ++i) {
            auto* b = Buildings[i];
            if (b->House == Houses[1] && b->Class == BuildingTypes[0] && !b->IsInLimbo)
                return u && u->IsSelected && u->What_Action(b) == ACTION_CAPTURE && click(b->Center_Coord());
        }
        return false;
    }
    if (!network_ready && Frame > capture_save && !u && !base_at(1).deployed && base().buildings == 3) {
        std::printf("ra2: engineer captured the construction yard at frame %d\n", Frame);
        return push_key(SDL_SCANCODE_F12);
    }
    return Frame < 1550;
}

// The unpowered sentry in examples/sentry.map has a stationary target.
bool restore_power(bool finished)
{
    auto* plant = Map[neutral].Cell_Building();
    auto* u = engineer();
    if (!plant) return false;
    if (Frame == 32)
        return !PlayerPtr->Power && PlayerPtr->Drain == 20 && u && click(u->PositionCoord);
    if (Frame == 36)
        return u && u->IsSelected && u->What_Action(plant) == ACTION_CAPTURE && click(plant->Center_Coord());
    return !finished || (plant->House == PlayerPtr && PlayerPtr->Power == 100 && PlayerPtr->Drain == 20);
}

// Give one engineer at a time a normal capture order. Let the engine
// decide whether the site can be captured, and when it changes hands.
bool relief(bool finished)
{
    const Cell sites[] = {{16,22}, {22,16}, {20,20}};
    int held = 0;
    auto* u = engineer();
    for (int i = 0; i < 3; ++i) {
        auto* site = Map[sites[i]].Cell_Building();
        if (!site) return false;
        if (site->House == PlayerPtr) ++held;
        const int start = 32 + 47*i;
        if (Frame == start)
            return u && click(u->PositionCoord);
        if (Frame == start + 4)
            return u && u->IsSelected && u->What_Action(site) == ACTION_CAPTURE && click(site->Center_Coord());
    }
    if (Frame % 15 == 0 || finished)
        std::printf("ra2: relief %d held %d credits %d\n", Frame, held, int(PlayerPtr->Available_Money()));
    return !finished || (held == 3 && !u);
}

bool relief_disk()
{
    auto* service = Map[Cell(16, 22)].Cell_Building();
    if (!service || service->House != PlayerPtr || PlayerPtr->GetInfSelfHealStep() != 4) return false;
    for (int i = 0; i < Infantry.Count(); ++i) {
        const auto* u = Infantry[i];
        if (u->House != PlayerPtr || u->IsInLimbo || u->Class->IsEngineer) continue;
        std::printf(" relief %d %d %d %d", u->Strength, PlayerPtr->GetUnitSelfHealStep(),
                    service->CashProductionTimer.Value(), int(PlayerPtr->Available_Money()));
        return true;
    }
    return false;
}

bool engineer_disk_state(bool battle)
{
    auto* u = engineer();
    if (!u || !u->IsSelected || u->Get_Mission() != MISSION_CAPTURE) return false;
    if (!battle) {
        auto sites = engineer_sites();
        if (sites.lost || sites.health != 400 || sites.workshop || sites.plant) return false;
    }
    std::printf(" engineer %d %d %d", u->PositionCoord.X, u->PositionCoord.Y, u->Group);
    return true;
}

bool EngineerExercise::input(bool paused, int saved)
{
    using events::push_key;
    if (stage == 6) {
        if (Frame < 4) return true;
        ++stage;
        auto sites = engineer_sites();
        return !sites.lost && sites.health == 200 && !sites.workshop && !sites.plant &&
               !engineer() && !state().offers[int(Item::vehicle)].deployed && push_key(SDL_SCANCODE_F12);
    }
    // Snapshot both the moving engineer and the new owner's completed vehicle.
    if (stage == 1 || stage == 4) {
        if (saved < 0 || Frame > saved + 20) return false;
        if (Frame == saved + 20) {
            ++stage;
            return push_key(SDL_SCANCODE_F9);
        }
        return true;
    }
    if (!engineer_orders()) return false;
    if (stage == 2 || stage == 5) {
        ++stage;
        return saved == Frame && paused && push_key(stage == 6 ? SDL_SCANCODE_R : SDL_SCANCODE_SPACE);
    }
    if ((stage == 0 && Frame == engineer_save) || (stage == 3 && Frame == engineer_end)) {
        ++stage;
        return push_key(SDL_SCANCODE_F5);
    }
    return true;
}
}
