// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_naval.h"
#include "base_controls_test.h"
#include "production_mission_test.h"
#include "trial_sidebar.h"
#include "base_mission_test.h"
#include "factory_panel.h"
#include <cstdio>
#include <cstdlib>
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "_rect.h"
#include "_tactica.h"
#include "ccini.h"
#include "building.h"
#include "builtype.h"
#include "cell.h"
#include "tactical.h"
#include "house.h"
#include "infantry.h"
#include "ilocos.h"
#include "unit.h"
#include "scenario.h"
#include "session.h"
#include "unittype.h"

namespace ra2::factory {
bool on_island(int x, int y)
{
    return x >= 22 && x <= 23 && y >= 15 && y <= 17;
}

namespace {
const Cell dock_site(19, 18), goal(24, 16), sea(21, 15), island(23, 16);

bool click(const Coord& coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(coord, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y}, button);
}

bool uses_locomotion(const UnitClass* boat, const CLSID& expected)
{
    IPersistPtr persist(boat->Locomotion);
    CLSID id;
    return persist && SUCCEEDED(persist->GetClassID(&id)) && id == expected;
}

struct Fleet {
    UnitClass *lead = nullptr, *patrol = nullptr, *foe = nullptr, *ferry = nullptr;
    bool in_water = true;

    Fleet()
    {
        for (int i = 0; i < Units.Count(); ++i) {
            auto* u = Units[i];
            if (u->IsInLimbo || u->Strength <= 0 || !u->Class->Naval) continue;
            if (u->Class->MaxPassengers) {
                if (u->House == PlayerPtr && !ferry) ferry = u;
                continue;
            }
            in_water &= Map[u->Get_Cell()].Land_Type() == LAND_WATER;
            if (u->House != PlayerPtr) foe = u;
            else if (!lead) lead = u;
            else patrol = u;
        }
    }
};
}

// Both save and replay exercises launch the second boat via SDL orders.
bool launch_test_boat()
{
    using events::push_key;
    if (Frame == 4) return push_key(SDL_SCANCODE_8);
    auto s = state();
    if (s.ready == Item::shipyard) return click(dock_site.As_Coord());
    if (Frame == 190) return s.offers[int(Item::shipyard)].deployed && push_key(SDL_SCANCODE_9);
    const Fleet fleet;
    auto* patrol = fleet.patrol;
    if (!fleet.in_water) return false;
    if (Frame == 10) return Infantry.Count() && click(Infantry[0]->PositionCoord);
    if (Frame == 16) return Infantry.Count() && Infantry[0]->IsSelected && fleet.ferry && click(fleet.ferry->PositionCoord);
    if (Frame == 260) return patrol && click(patrol->PositionCoord);
    if (Frame == 266) return patrol && patrol->IsSelected && click(goal.As_Coord());
    if (Frame == 300) return patrol && patrol->Get_Mission() == MISSION_MOVE && s.aboard == 1;
    if (Frame == 395) return patrol && fleet.foe && click(fleet.foe->PositionCoord);
    if (Frame == 669) return patrol && click(patrol->PositionCoord, SDL_BUTTON_RIGHT);
    if (Frame == 675) return naval_combat_complete() && fleet.ferry && click(fleet.ferry->PositionCoord);
    if (Frame == 683) return fleet.ferry && fleet.ferry->IsSelected && click(sea.As_Coord());
    if (Frame == 820) return fleet.ferry && fleet.ferry->Get_Cell() == sea && click(island.As_Coord());
    if (Frame == 970) return fleet.ferry && s.at_island && click(fleet.ferry->PositionCoord);
    return true;
}

static Cell lake_position(int offset)
{
    const auto home = Scen->Get_Waypoint_Coord(0).As_Cell();
    return Cell(home.X + 3 + offset, home.Y + 1 + offset);
}

bool landing_battle()
{
    return RuleINI->Get_Bool("TrialLanding", "Enabled", false);
}

bool launch_test_fleet()
{
    using events::push_key;
    if (Frame == 4) return push_key(SDL_SCANCODE_D);
    if (Frame == 55) return base().deployed && push_key(SDL_SCANCODE_8);
    const auto s = state();
    if (s.ready == Item::shipyard) return click(lake_position(0).As_Coord());
    if (Frame == 210) return s.offers[int(Item::shipyard)].deployed && push_key(SDL_SCANCODE_9);
    const Fleet fleet;
    auto* ship = fleet.lead;
    if (!fleet.in_water) return false;
    if (Frame == 295) return ship && click(ship->PositionCoord);
    const bool strait = landing_battle();
    const Cell waypoint = strait ? Cell(28, 23) : lake_position(6);
    if (Frame == 301) return ship && ship->IsSelected && click(waypoint.As_Coord());
    if (Frame == fleet_save) return ship && ship->IsSelected && ship->Get_Mission() == MISSION_MOVE;
    if (Frame == 480 && (!ship || ship->Get_Cell() != waypoint)) return false;
    const int end = strait ? 1700 : 480;
    return Frame == end ? push_key(SDL_SCANCODE_F12) : Frame < end;
}

bool fleet_disk_state(bool channel)
{
    const Fleet fleet;
    // The external channel exercise deploys the base and watches the
    // opposing transport. Only the built-in fleet starts a local patrol.
    if (!channel) {
        auto* ship = fleet.lead;
        if (!ship || !fleet.in_water || !ship->IsSelected || !uses_locomotion(ship, CLSID_ShipLocomotion)) return false;
        std::printf(" patrol %d %d", ship->PositionCoord.X, ship->PositionCoord.Y);
    }
    if (landing_battle()) {
        for (int i = 0; i < Units.Count(); ++i) {
            auto* ferry = Units[i];
            if (ferry->House == PlayerPtr || ferry->IsInLimbo || ferry->Strength <= 0 || !ferry->Class->Naval ||
                !ferry->Class->MaxPassengers || !ferry->Cargo.How_Many()) continue;
            auto* man = ferry->Cargo.Attached_Object();
            if (!man || !man->IsInLimbo || man->House != ferry->House || man->Fetch_RTTI() != RTTI_INFANTRY) return false;
            std::printf(" aboard %d %d", ferry->ID, man->ID);
        }
        for (int i = 0; i < Infantry.Count(); ++i) {
            auto* man = Infantry[i];
            if (man->House == PlayerPtr || man->IsInLimbo) continue;
            std::printf(" ashore %d %d %d", man->ID, man->PositionCoord.X, man->PositionCoord.Y);
            if (man->Get_Mission() != MISSION_ATTACK || !man->TarCom) continue;
            for (int j = 0; j < Buildings.Count(); ++j) {
                auto* b = Buildings[j];
                if (b == man->TarCom && b->House && !man->House->Is_Ally(b->House))
                    std::printf(" target %d %d", b->ID, b->Strength);
            }
        }
    }
    return true;
}

bool naval_combat_complete()
{
    const Fleet fleet;
    auto* boat = fleet.patrol;
    return !fleet.foe && fleet.in_water && boat && boat->Strength < boat->Class->MaxStrength;
}

bool LandingExercise::attack(int first)
{
    if (first < 1 || first >= Session.MaxPlayers || Session.MaxPlayers > 8 ||
        Houses.Count() < Session.MaxPlayers) return false;
    // If the first soldier dies, the other landing parties can still win.
    bool hit = false, embarked = true;
    for (int seat = first; seat < Session.MaxPlayers; ++seat) {
        auto& group = fleets[seat - first];
        hit |= group.watch_landing(seat);
        embarked &= group.boarded();
    }
    return hit && embarked;
}

bool FleetExercise::watch_landing(int seat)
{
    if (landing == Landing::off) landing = Landing::boarding;
    if (landing != Landing::hit) observe_landing(seat);
    return landing == Landing::hit;
}

// Observe the original AI without issuing any orders to its units. Capture
// IDs after the trial's F9 reload, when the new object lists are in place.
void FleetExercise::observe_landing(int seat)
{
    auto* owner = Houses[seat];
    UnitClass* ferry = nullptr;
    for (int i = 0; i < Units.Count(); ++i) {
        auto* u = Units[i];
        if (u->House == owner && !u->IsInLimbo && u->Strength > 0 &&
            u->Class->Naval && u->Class->MaxPassengers && (carrier < 0 || u->ID == carrier)) {
            ferry = u;
            break;
        }
    }
    InfantryClass* man = nullptr;
    for (int i = 0; i < Infantry.Count(); ++i) {
        auto* u = Infantry[i];
        if (u->House == owner && u->Strength > 0 &&
            (passenger < 0 ? ferry && ferry->Cargo.Attached_Object() == u : u->ID == passenger)) {
            man = u;
            break;
        }
    }
    if (Frame % 450 == 0)
        std::printf("ra2: landing step %d frame %d ferry %d,%d mission %d cargo %d infantry %d\n",
                    int(landing), Frame, ferry ? ferry->Get_Cell().X : -1, ferry ? ferry->Get_Cell().Y : -1,
                    ferry ? int(ferry->Get_Mission()) : -1, ferry ? ferry->Cargo.How_Many() : 0, Infantry.Count());
    if (!man) return;
    // Use the same land zones the AI checks before assembling a team.
    // The shores can be reversed or vertical on an imported map.
    auto on_shore = [](Cell p, int player) {
        const Cell home = Scen->Get_Waypoint_Cell(player);
        return Map[p].Land_Type() != LAND_WATER &&
               Map.Get_Cell_Zone(&p, MZONE_NORMAL, false) == Map.Get_Cell_Zone(&home, MZONE_NORMAL, false);
    };
    if (landing == Landing::boarding || landing == Landing::crossing) {
        if (!ferry || !man->IsInLimbo || ferry->Cargo.Attached_Object() != man) return;
        const Cell p = ferry->Get_Cell();
        if (landing == Landing::boarding && on_shore(p, seat)) {
            carrier = ferry->ID;
            passenger = man->ID;
            landing = Landing::crossing;
            if (Session.MaxPlayers > 2)
                std::printf("ra2: seat %d embarked infantry %d\n", seat + 1, passenger);
            std::printf("ra2: AI infantry %d boarded ferry %d at %d,%d\n", passenger, carrier, p.X, p.Y);
        } else if (landing == Landing::crossing && Map[p].Land_Type() == LAND_WATER) {
            landing = Landing::unloading;
            std::printf("ra2: AI ferry crossed water at %d,%d\n", p.X, p.Y);
        }
        return;
    }
    if (man->IsInLimbo) return;
    if (landing == Landing::unloading) {
        const Cell p = man->Get_Cell();
        if (!ferry || ferry->Cargo.How_Many()) return;
        int shore = 0;
        while (shore < Session.MaxPlayers && (owner->Is_Ally(Houses[shore]) || !on_shore(p, shore))) ++shore;
        if (shore == Session.MaxPlayers) return;
        landing = Landing::attacking;
        std::printf("ra2: AI infantry %d landed at %d,%d\n", passenger, p.X, p.Y);
    }
    if (man->Get_Mission() != MISSION_ATTACK || !man->TarCom) return;
    for (int i = 0; i < Buildings.Count(); ++i) {
        auto* b = Buildings[i];
        if (b->IsInLimbo || man->TarCom != b || !b->House || owner->Is_Ally(b->House) ||
            b->House->HeapID < 0 || b->House->HeapID >= Session.MaxPlayers) continue;
        if (target != b->ID) {
            target = b->ID;
            strength = b->Strength;
        } else if (b->Strength < strength) {
            landing = Landing::hit;
            if (Session.MaxPlayers > 2)
                std::printf("ra2: landing from seat %d hit enemy seat %d\n", seat + 1, b->House->HeapID + 1);
            std::printf("ra2: AI landing attack OK, infantry %d hit building %d (%d to %d) at frame %d\n",
                        passenger, target, strength, b->Strength, Frame);
        }
        break;
    }
}

// On the strait a wing can destroy the yard and dock before the ferry
// unloads. Buy two power plants while waiting. They keep the player in
// the fight if the aircraft destroy the original base.
static bool expand_shore(const State& s)
{
    const auto& power = s.offers[int(Item::power)];
    if (power.deployed >= 2) return true;
    if (power.phase == Phase::available) return order(Item::power);
    if (power.phase != Phase::ready) return true;
    const auto home = Scen->Get_Waypoint_Cell(0);
    for (int dx : {-3, 0, 3})
        if (place(home.X+dx,home.Y+3,Item::power)) return true;
    return false;
}

// Exercise both the built-in lake and a two-player field exported with
// --seed 123 --lake. The latter needs a trip to the coast first.
bool FleetExercise::input(bool paused, int saved, bool engine_sidebar, bool coastal)
{
    using events::push_key;
    const auto s = state();
    const auto& dock = s.offers[int(Item::shipyard)];
    const auto& boat = s.offers[int(Item::boat)];
    auto order = [&](Item item) {
        if (engine_sidebar) return select_icon_order(item, stage);
        ++stage;
        return click_panel_order(item);
    };
    const Fleet fleet;
    auto* ship = fleet.lead;
    const auto* site = coastal ? harbor() : nullptr;
    if (coastal && !site) return false;
    if (stage == 0 && Frame == 4 && landing_battle())
        landing = Landing::boarding;
    const bool assault = landing != Landing::off;
    if (assault && landing != Landing::hit && stage >= 10 && stage <= 12) observe_landing();
    if (assault && flight() && !coastal && (stage == 11 || stage == 12) && Frame < 900 &&
        !expand_shore(s)) return false;
    const Cell shore = site ? Cell(site->dock_x, site->dock_y) : lake_position(0);
    // Keep the player's patrol outside firing range of the landing route.
    const Cell waypoint = site ? Cell(site->sea_x, site->sea_y) : assault ? Cell(28, 23) : lake_position(6);
    const bool combat = !assault && std::getenv("RA2_TEST_FLEET_AI") != nullptr;
    if (coastal && stage == 0) {
        if (!move_yard(site)) return false;
        if (Frame == harbor_deployment + 59) {
            if (Map[shore].Land_Type() != LAND_WATER) return false;
            TacticalMap->Set_Tactical_Position(Map[shore].Center_Coord());
            ++stage;
        }
        return true;
    }
    if (Frame > (assault ? 2500 : coastal ? 1500 : combat ? 1250 : 680)) {
        std::fprintf(stderr, "ra2: dock %d, boats %d, ferries %d, enemy ships %d, cash %d\n",
                     dock.deployed, boat.deployed, s.offers[int(Item::ferry)].deployed, s.enemy_ships, s.credits);
        return false;
    }
    switch (stage) {
    case 0: if (Frame == 4) {
        ++stage;
        return base().mobile && Map[shore].Land_Type() == LAND_WATER && push_key(SDL_SCANCODE_D);
    } break;
    case 1: if (Frame >= 50 && dock.phase == Phase::available) return order(Item::shipyard);
        break;
    case 2: if (s.ready == Item::shipyard) {
        const Cell land = site ? Cell(site->base_x, site->base_y) : Cell(shore.X - 6, shore.Y - 1);
        if (!can_place(shore.X, shore.Y) || can_place(land.X, land.Y)) return false;
        if (engine_sidebar) return order(Item::shipyard);
        ++stage;
    } break;
    case 3: if (!engine_sidebar || Map.PendingObject) {
        ++stage;
        Cell site = shore;
        if (engine_sidebar) site -= Map.ZoneOffset;
        return click(Map[site].Center_Coord());
    } break;
    case 4: if (dock.deployed && boat.phase == Phase::available) return order(Item::boat);
        break;
    case 5: if (ship && !ship->IsInLimbo && ship->Get_Mission() != MISSION_UNLOAD) {
        ++stage;
        return uses_locomotion(ship, CLSID_ShipLocomotion) && click(ship->PositionCoord);
    } break;
    case 6: if (ship && ship->IsSelected) {
        ++stage;
        return click(Map[waypoint].Center_Coord());
    } break;
    case 7: if (ship && ship->Get_Mission() == MISSION_MOVE) {
        x = ship->PositionCoord.X;
        y = ship->PositionCoord.Y;
        z = ship->PositionCoord.Z;
        ++stage;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 8: if (saved >= 0 && Frame == saved + 20) {
        ++stage;
        return ship && ship->PositionCoord != Coord(x, y, z) && push_key(SDL_SCANCODE_F9);
    } break;
    case 9:
        ++stage;
        return paused && Frame == saved && ship && ship->PositionCoord == Coord(x, y, z) &&
               ship->Get_Mission() == MISSION_MOVE && push_key(SDL_SCANCODE_SPACE);
    case 10: if (ship && ship->Get_Cell() == waypoint) return order(Item::ferry);
        break;
    case 11: if (fleet.ferry && Frame >= 575) {
        // Verify the shipyard as soon as it has built both ships. An air
        // strike may sink it later, before the enemy disembarks.
        if (!dock.deployed || !uses_locomotion(fleet.ferry, CLSID_HoverLocomotion)) return false;
        ++stage;
    } break;
    case 12: if (fleet.ferry) {
        int yards = 0;
        for (int i = 0; i < Buildings.Count(); ++i) {
            auto* b = Buildings[i];
            if (!b->IsInLimbo && b->House != PlayerPtr && b->Class->Naval) ++yards;
        }
        // Aircraft may finish the base before a landed soldier can fire.
        // In a combined attack verify the disembarkation separately.
        if (assault && (!yards || (landing != Landing::hit && !(flight() && landing == Landing::attacking)))) break;
        if (combat) {
            if (!yards || !ship || !fleet.foe || !fleet.in_water) break;
            if (ship->Strength == ship->Class->MaxStrength &&
                fleet.foe->Strength == fleet.foe->Class->MaxStrength) break;
            std::printf("ra2: naval combat at frame %d, patrol strength %d vs %d\n", Frame,
                        ship->Strength, fleet.foe->Strength);
        }
        std::printf("ra2: lake fleet %d, other yards %d, enemy ships %d\n", boat.deployed, yards, s.enemy_ships);
        ++stage;
        return push_key(SDL_SCANCODE_R);
    } break;
    case 13: if (Frame == 4) {
        ++stage;
        return base().mobile && !dock.deployed && !ship && push_key(SDL_SCANCODE_F12);
    } break;
    }
    return true;
}

bool NavalExercise::input(bool paused, int saved, bool engine_sidebar)
{
    using events::push_key;
    if (Frame > 1650) return false;
    const auto s = state();
    const auto& dock = s.offers[int(Item::shipyard)];
    const auto& boat = s.offers[int(Item::boat)];
    const auto& vehicle = s.offers[int(Item::vehicle)];
    const Fleet fleet;
    auto *lead = fleet.lead, *patrol = fleet.patrol, *foe = fleet.foe;
    auto* ferry = fleet.ferry;
    auto* troop = Infantry.Count() ? Infantry[0] : nullptr;
    UnitClass* car = nullptr;
    for (int i = 0; i < Units.Count(); ++i)
        if (!Units[i]->Class->Naval) car = Units[i];
    if (stage >= 19 && stage < 35 && (!troop || !ferry || !car)) return false;
    if (!fleet.in_water) return false;
    switch (stage) {
    case 0: if (Frame == 4) {
        ++stage;
        auto& sea = Map[dock_site];
        auto& island = Map[Cell(23, 17)];
        return s.enemy_ships == 1 && boat.deployed == 1 && lead && foe &&
               uses_locomotion(lead, CLSID_ShipLocomotion) && uses_locomotion(foe, CLSID_ShipLocomotion) &&
               dock.phase == Phase::available && boat.phase == Phase::locked &&
               sea.Is_Clear_To_Move(SPEED_FLOAT, false, false) &&
               !sea.Is_Clear_To_Move(SPEED_TRACK, false, false) &&
               !island.Is_Clear_To_Move(SPEED_FLOAT, false, false) &&
               island.Is_Clear_To_Move(SPEED_TRACK, false, false) && push_key(SDL_SCANCODE_8);
    } break;
    case 1: if (s.ready == Item::shipyard) {
        ++stage;
        return !can_place(13, 19) && !can_place(18, 18) && click(Cell(18, 18).As_Coord());
    } break;
    case 2:
        ++stage;
        return s.ready == Item::shipyard && can_place(dock_site.X, dock_site.Y) && click(dock_site.As_Coord());
    case 3: if (dock.deployed && boat.phase == Phase::available) {
        if (engine_sidebar) return select_icon_order(Item::boat, stage);
        ++stage;
        return push_key(SDL_SCANCODE_9);
    } break;
    case 4: if (boat.phase == Phase::working && boat.percent > 10) {
        ++stage;
        return push_key(SDL_SCANCODE_P);
    } break;
    case 5: if (boat.phase == Phase::paused) {
        ++stage;
        return push_key(SDL_SCANCODE_P);
    } break;
    case 6: if (patrol && boat.deployed == 2) {
        ++stage;
        return uses_locomotion(patrol, CLSID_ShipLocomotion) && !Map[patrol->Get_Cell()].Cell_Building() &&
               click(patrol->PositionCoord);
    } break;
    case 7: if (patrol && patrol->IsSelected) {
        ++stage;
        return click(goal.As_Coord());
    } break;
    case 8: if (patrol && patrol->Get_Mission() == MISSION_MOVE) {
        ++stage;
        x = patrol->PositionCoord.X;
        y = patrol->PositionCoord.Y;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 9: if (saved >= 0 && Frame == saved + 40) {
        ++stage;
        return patrol && patrol->PositionCoord != Coord(x, y, 0) && push_key(SDL_SCANCODE_F9);
    } break;
    case 10:
        ++stage;
        return saved == Frame && paused && patrol && patrol->PositionCoord == Coord(x, y, 0) &&
               uses_locomotion(patrol, CLSID_ShipLocomotion) && patrol->IsSelected && push_key(SDL_SCANCODE_SPACE);
    case 11: if (patrol && patrol->Get_Cell() == goal) {
        ++stage;
        return foe && click(foe->PositionCoord);
    } break;
    case 12:
        attacked |= patrol && foe && patrol->Get_Mission() == MISSION_ATTACK && patrol->TarCom == foe;
        sinking |= foe && foe->IsSinking;
        if (attacked && sinking && !s.enemy_ships && naval_combat_complete()) {
            ++stage;
            return push_key(SDL_SCANCODE_2);
        }
        break;
    case 13: if (s.ready == Item::workshop) {
        ++stage;
        return !can_place(20, 13) && can_place(13, 20) && click(Cell(13, 20).As_Coord());
    } break;
    case 14: if (vehicle.phase == Phase::available) {
        ++stage;
        return push_key(SDL_SCANCODE_4) && push_key(SDL_SCANCODE_9);
    } break;
    case 15: if (boat.percent > 10 && vehicle.percent > 0) {
        ++stage;
        return push_key(SDL_SCANCODE_P);
    } break;
    case 16: if (boat.phase == Phase::paused) {
        ++stage;
        return vehicle.phase == Phase::working && push_key(SDL_SCANCODE_C);
    } break;
    case 17: if (!boat.count && vehicle.deployed) {
        if (boat.deployed != 2 || s.enemy_ships) return false;
        if (engine_sidebar) return select_icon_order(Item::ferry, stage);
        ++stage;
        return push_key(SDL_SCANCODE_0);
    } break;
    case 18: if (s.offers[int(Item::ferry)].deployed == 2) {
        ++stage;
        return boat.deployed == 2 && patrol && click(patrol->PositionCoord, SDL_BUTTON_RIGHT);
    } break;
    case 19: if (!CurrentObject.Count()) {
        ++stage;
        return uses_locomotion(ferry, CLSID_HoverLocomotion) && click(car->PositionCoord);
    } break;
    case 20: if (car->IsSelected) {
        ++stage;
        // Leave the workshop exit and approach the transport on dry land.
        return click(Cell(15, 16).As_Coord());
    } break;
    case 21: if (car->Get_Mission() == MISSION_GUARD && car->Get_Cell() == Cell(15, 16)) {
        ++stage;
        return click(ferry->PositionCoord);
    } break;
    case 22: if (s.aboard == 1 && car->IsInLimbo) {
        ++stage;
        return click(troop->PositionCoord);
    } break;
    case 23: if (troop->IsSelected) {
        ++stage;
        return click(ferry->PositionCoord);
    } break;
    case 24: if (s.aboard == 2 && troop->IsInLimbo) {
        ++stage;
        return ferry->Cargo.How_Many() == 2 && click(ferry->PositionCoord);
    } break;
    case 25: if (ferry->IsSelected) {
        ++stage;
        return events::push_group(SDL_SCANCODE_0, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL);
    } break;
    case 26: if (ferry->Group == 9) {
        ++stage;
        return click(ferry->PositionCoord, SDL_BUTTON_RIGHT);
    } break;
    case 27: if (!CurrentObject.Count()) {
        ++stage;
        return events::push_group(SDL_SCANCODE_0, SDL_SCANCODE_LALT, SDL_KMOD_ALT);
    } break;
    case 28: if (ferry->IsSelected) {
        ++stage;
        return click(sea.As_Coord());
    } break;
    case 29: if (ferry->Get_Cell() == sea) {
        ++stage;
        return Map[sea].Land_Type() == LAND_WATER && s.aboard == 2 && push_key(SDL_SCANCODE_F5);
    } break;
    case 30: if (saved >= 0 && Frame == saved + 20) {
        ++stage;
        return push_key(SDL_SCANCODE_F9);
    } break;
    case 31:
        ++stage;
        return saved == Frame && paused && ferry->Get_Cell() == sea && troop->IsInLimbo &&
               car->IsInLimbo && ferry->Cargo.How_Many() == 2 && ferry->IsSelected &&
               uses_locomotion(ferry, CLSID_HoverLocomotion) && push_key(SDL_SCANCODE_SPACE);
    case 32: if (Frame >= saved + 9) {
        ++stage;
        return click(island.As_Coord());
    } break;
    case 33: if (s.at_island && ferry->Get_Mission() == MISSION_GUARD) {
        ++stage;
        // Exercise both controls with the same mixed cargo after a reload.
        if (engine_sidebar)
            return CurrentObject.Count() == 1 && CurrentObject[0] == ferry &&
                   ferry->Cargo.How_Many() == 2 && troop->IsInLimbo && car->IsInLimbo &&
                   events::push_group(SDL_SCANCODE_D, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL);
        return click(ferry->PositionCoord);
    } break;
    case 34: if (!s.aboard && s.landed == 2 && !troop->IsInLimbo && !car->IsInLimbo) {
        ++stage;
        return !ferry->Cargo.How_Many() && push_key(SDL_SCANCODE_R);
    } break;
    case 35: if (Frame == 4) {
        ++stage;
        return !s.aboard && !s.landed && foe && lead && !patrol && !dock.deployed &&
               !car && troop && ferry && push_key(SDL_SCANCODE_F12);
    } break;
    }
    return true;
}
}
