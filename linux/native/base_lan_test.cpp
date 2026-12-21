// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise both players' panels through the same events a local user sends.
#include "base_lan_test.h"
#include "trial_shields.h"
#include "trial_sidebar.h"
#include "factory_panel.h"
#include "trial_engineer.h"
#include "base_controls_test.h"
#include "base_mission_test.h"
#include "input_events.h"
#include "lan_lobby.h"
#include "lan_save.h"
#include "lan_mission_test.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "cell.h"
#include "tactical.h"
#include "house.h"
#include "building.h"
#include "aircraft.h"
#include "airctype.h"
#include "infantry.h"
#include "unit.h"
#include "unittype.h"
#include "_rules.h"
#include "rules.h"
#include "event.h"
#include "session.h"
#include "queue.h"
#include "scenario.h"
#include <cstdio>
#include <cstdlib>

extern unsigned int DAT_00AC51FC;

namespace ra2::factory {
namespace {
bool click(const Coord& target)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(target, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y});
}
}

// On the generated flat map both players set rally points. The guest sells
// the barracks after its rifleman arrives, then repairs the yard under fire.
// The host also tries both tools on the opponent; neither should post orders.
bool LanExercise::service(bool host)
{
    using events::push_key;
    auto* shop = Map[Cell(20, 18)].Cell_Building();
    auto* post = Map[Cell(34, 37)].Cell_Building();
    auto* yard = Map[Cell(37, 37)].Cell_Building();
    const Cell tank(22, 26), soldier(32, 36);
    auto* own = host ? shop : post;
    if (Frame == 221) return own && click(own->Center_Coord());
    if (Frame == 227) return own && own->IsSelected && click(Map[host ? tank : soldier].Center_Coord());
    if (Frame == 280) return shop && post && shop->ArchiveTarget == &Map[tank] &&
                             post->ArchiveTarget == &Map[soldier];
    if (host) {
        if (Frame == 438 || Frame == 447) return push_key(SDL_SCANCODE_L);
        if (Frame == 442) return Map.IsSellMode && post && click(post->Center_Coord());
    } else {
        if (Frame == 450) {
            // The guest has the panel open; the host has the minimap.
            return Infantry.Count() == 1 && Infantry[0]->Get_Cell() == soldier &&
                   events::push_click(std::getenv("RA2_TRIAL_SIDEBAR") ? SDL_Point{744, 177} : SDL_Point{751, 488});
        }
        if (Frame == 455) return Map.IsSellMode && post && click(post->Center_Coord());
    }
    // Check the refund and the absence of the building on both peers.
    const int refunded = Rule->MPMoney - 160 - 100 + 80;
    if (Frame == 509) return !post && base(host).credits == refunded && (host || push_key(SDL_SCANCODE_L));
    if (repairing < 0 && yard && yard->Can_Repair()) {
        repairing = Frame;
        return push_key(SDL_SCANCODE_K);
    }
    if (repairing >= 0 && Frame == repairing + 5)
        return Map.IsRepairMode && yard && click(yard->Center_Coord());
    if (repairing >= 0 && Frame == repairing + 48)
        return yard && yard->IsRepairing && base(host).credits < refunded && push_key(SDL_SCANCODE_K);
    return true;
}

// Four human seats, teamed 1 1 2 2. Each yard has one empty 2x2 site on
// its inward side. Every peer tests the same tiles before anyone builds.
static bool ally_orders(int& stage, game::LanSeats seats)
{
    using events::push_key;
    if (seats.count != 4 || seats.computers || !Session.Options.BuildOffAlly || Frame > 550) return false;
    const int me = seats.local, ally = me ^ 1;
    const auto site = [](int seat) {
        const auto yard = base_at(seat);
        return Cell(yard.x + (seat == 0 || seat == 3 ? 3 : -3), yard.y);
    };
    if (Frame == 4 + me) {
        stage = 1;
        return base().mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame == 55 + me) {
        stage = 2;
        return base().deployed && push_key(SDL_SCANCODE_6);
    }
    if (Frame == 160) {
        if (stage != 2 || state().ready != Item::power) return false;
        unsigned allowed = 0;
        for (int i = 0; i < seats.count; ++i) {
            if (!base_at(i).deployed) return false;
            const auto cell = site(i);
            if (can_place(cell.X, cell.Y, Item::power)) allowed |= 1u << i;
        }
        std::printf("ally-sites %d %u\n", me + 1, allowed);
        if (allowed != (me < 2 ? 3u : 12u)) return false;
        stage = 3;
    }
    // Seats 1 and 3 place before F6 at frame 190. Seats 2 and 4 keep
    // completed plants in their factories across the save and reconnect.
    const bool later = me & 1;
    const int when = later ? 290 : 165;
    if (Frame == 165) {
        if (stage != 3) return false;
        stage = 4;
    }
    if (later && Frame == 272) return push_key(SDL_SCANCODE_6);
    if (Frame == when - 12) return push_key(SDL_SCANCODE_HOME);
    if (Frame > when - 12 && Frame <= when - 12 + seats.index(ally))
        return push_key(SDL_SCANCODE_TAB);
    if (Frame == when) {
        const auto cell = site(ally), enemy = site(ally ^ 2);
        return can_place(cell.X, cell.Y, Item::power) && !can_place(enemy.X, enemy.Y, Item::power) &&
               click(Map[cell].Center_Coord());
    }
    if (Frame == 270 || Frame == 340) {
        if (stage != 4) return false;
        unsigned placed = 0;
        for (int i = 0; i < seats.count; ++i) {
            auto* plant = Map[site(i)].Cell_Building();
            if (!plant) continue;
            const int owner = i ^ 1;
            if (plant->Class != BuildingTypes[4] || plant->House != Houses[owner] || plant->IsInLimbo ||
                plant->Strength <= 0) return false;
            placed |= 1u << owner;
        }
        const auto s = state();
        std::printf("ally-power %d %u %d %d\n", Frame, placed, s.supply, s.credits);
        const bool pending = later && Frame == 270;
        if (placed != (Frame == 270 ? 5u : 15u) || s.credits != Rule->MPMoney - 160 ||
            s.supply != (pending ? 200 : 300) || s.ready != (pending ? Item::power : Item::none)) return false;
        if (Frame == 340) stage = 5;
    }
    if (me < 2 && Frame == 355 + 15 * me)
        return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
    return true;
}

// Keep the original takeoff orders. Only sell the pads after each player
// has used the shield and recovered from the resulting power outage.
static constexpr int shield_delay = 650;

static BuildingClass* yard_of(int seat)
{
    for (int i = 0; i < Buildings.Count(); ++i) {
        auto* b = Buildings[i];
        if (b->House == Houses[seat] && b->Class == BuildingTypes[0] && !b->IsInLimbo && b->Strength > 0)
            return b;
    }
    return nullptr;
}

static bool group_shield_orders(int seat, const Base& mine)
{
    using events::push_key;
    if (Frame == 465 + seat) return push_key(SDL_SCANCODE_6);
    if (Frame == 585 + seat) return state().ready == Item::power && click_open_site(mine);
    // Space the casts apart so a shield shared accidentally between houses
    // cannot pass the per-seat timer comparison on all three machines.
    const int age = Frame - (900 + seat * 18);
    if (age == 0)
        return mine.buildings == 3 && PlayerPtr->Power == 300 && shield().ready && push_key(SDL_SCANCODE_F);
    if (age == 5) {
        auto* yard = yard_of(seat);
        return shield().targeting && yard && click(yard->Center_Coord());
    }
    if (age == 45 || age == 135 || age == 205) {
        auto* yard = yard_of(seat);
        const bool offline = age < 205;
        return yard && bool(yard->IsIronCurtained()) == (age == 45) &&
               (shield().blackout > 0) == offline && PlayerPtr->Power == (offline ? 0 : 300);
    }
    return true;
}

static bool group_orders(int& stage, game::LanSeats seats, bool protect)
{
    using events::push_key;
    const auto mine = base();
    if (Frame == 4 + seats.local) {
        ++stage;
        return mine.mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame >= 38 && Frame < 38 + seats.count) return push_key(SDL_SCANCODE_TAB);
    if (Frame == 55 + seats.local) {
        ++stage;
        return mine.deployed && push_key(flight() ? SDL_SCANCODE_8 : SDL_SCANCODE_1);
    }
    if (stage == 2 && state().ready != Item::none) {
        ++stage;
        return click_open_site(mine);
    }
    if (Frame == 180 + seats.local) {
        ++stage;
        return mine.buildings == 2 && push_key(flight() ? SDL_SCANCODE_9 : SDL_SCANCODE_3);
    }
    // Aircraft finish later than infantry. Leave time for the exit order
    // to reach every peer before checking that the plane has left limbo.
    const int time = Frame - (flight() ? 130 : 0);
    if (time == 310) {
        for (int i = 0; i < seats.count; ++i)
            if (base_at(i).buildings != 2 || base_at(i).troops != 1) return false;
        if (flight() && (Aircraft.Count() != seats.count || !push_key(SDL_SCANCODE_A))) return false;
        ++stage;
    }
    if (flight() && time == 315)
        return CurrentObject.Count() == 1 && click(Map[Cell(mine.x+3, mine.y)].Center_Coord());
    if (protect && !group_shield_orders(seats.local, mine)) return false;
    const int finish = time - (protect ? shield_delay : 0);
    if (finish > 750) return false;
    // Four seats: the host surrenders while the others continue.
    // The others sell their barracks or pad, then surrender.
    const auto teams = game::team_code();
    const bool host_leaves = seats.count == 4 && !game::teamed(teams, 0, seats.count - 1);
    if (host_leaves && !seats.local && time == 320) return push_key(SDL_SCANCODE_F12);
    if (host_leaves && time == 365 && !Houses[0]->IsDefeated) return false;
    if (!game::teamed(teams, seats.local, seats.count - 1)) {
        const int age = finish - 380 - 18 * seats.local;
        if (age == 0 && !Map.IsSellMode) return push_key(SDL_SCANCODE_L);
        if (age == 50)
            return mine.buildings == (protect ? 2 : 1) && mine.deployed &&
                   (!protect || (PlayerPtr->Power == 300 && !state().offers[int(Item::pad)].deployed)) &&
                   OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
        if (age == 5) {
            if (!Map.IsSellMode) return false;
            for (int i = 0; i < Buildings.Count(); ++i) {
                auto* building = Buildings[i];
                if (building->House == PlayerPtr && building->Strength > 0 && !building->IsInLimbo &&
                    building->Class != BuildingTypes[0] && (!protect || building->Class == BuildingTypes[5]))
                    return click(building->Center_Coord());
            }
            return false;
        }
    }
    return true;
}

// Both sides build a pad and a plane. The red pilot must land, reload
// and take off again to destroy both buildings under the fog of war.
static bool air_orders(int& stage, bool host)
{
    using events::push_key;
    if (Frame > 3500) return false;
    const auto own = base();
    if (Frame == 4) {
        ++stage;
        return own.mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame == 55) {
        ++stage;
        return own.deployed && push_key(SDL_SCANCODE_8);
    }
    if (stage == 2 && state().ready == Item::pad) {
        ++stage;
        return click_open_site(own);
    }
    if (Frame == 180) {
        ++stage;
        return own.buildings == 2 && push_key(SDL_SCANCODE_9);
    }
    if (Frame == 420) {
        ++stage;
        return own.troops == 1 && Aircraft.Count() == 2 && (!host || push_key(SDL_SCANCODE_END));
    }
    if (!host || stage < 5 || (!base(true).buildings && Session.Options.ShortGame)) return true;
    if (Frame % 30 == 0) return push_key(SDL_SCANCODE_A);
    if (Frame % 30 != 5 || !CurrentObject.Count()) return true;
    for (int i = 0; i < Aircraft.Count(); ++i) {
        auto* air = Aircraft[i];
        if (air->House != PlayerPtr || air->IsInLimbo || air->Strength <= 0) continue;
        if (air->Ammo < air->Class->MaxAmmo || air->Get_Mission() == MISSION_ATTACK) return true;
        for (int j = 0; j < Buildings.Count(); ++j) {
            auto* b = Buildings[j];
            if (b->House != Houses[1] || b->Strength <= 0 || b->IsInLimbo) continue;
            if (b->IsDiscoveredByPlayer && !Map.Is_Shrouded(b->Center_Coord()) &&
                (!Scen->Special.IsFogOfWar || !Map.Is_Fogged(b->Center_Coord())))
                return click(b->Center_Coord());
        }
        if (!Session.Options.ShortGame && !base(true).buildings) return attack_survivor(1);
        return click(Scen->Get_Waypoint_Coord(1));
    }
    return false;
}

// Both players build a shipyard, select their patrol and sail into range.
static bool fleet_orders(int& stage, bool host, bool field)
{
    using events::push_key;
    if (Frame > 700) return false;
    // External island maps define waypoint 91. Both built-in water maps
    // use the same central bay, with only the two starting waypoints.
    const bool channel = field && landing_battle();
    const auto own = base();
    if (Frame == 4) {
        ++stage;
        return own.mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame == 55) {
        ++stage;
        return own.deployed && push_key(SDL_SCANCODE_8);
    }
    if (stage == 2 && state().ready == Item::shipyard) {
        ++stage;
        if (channel && harbor()) {
            const auto& hint = *harbor();
            std::printf("ra2: local dock %d,%d for yard %d,%d\n",
                        hint.dock_x, hint.dock_y, hint.base_x, hint.base_y);
            return can_place(hint.dock_x, hint.dock_y) && click(Map[Cell(hint.dock_x, hint.dock_y)].Center_Coord());
        }
        return click_open_site(own);
    }
    if (Frame == 210) {
        ++stage;
        return own.buildings == 2 && push_key(SDL_SCANCODE_9);
    }
    if (Frame == 310) {
        ++stage;
        return own.troops == 1 && base(true).troops == 1 && push_key(SDL_SCANCODE_A);
    }
    if (Frame == 312 && channel)
        TacticalMap->Set_Tactical_Position(Scen->Get_Waypoint_Coord(91));
    if (Frame == 315) {
        const Cell target = channel ? Scen->Get_Waypoint_Cell(91) :
                            host ? Cell(26, 26) : Cell(28, 28);
        return CurrentObject.Count() == 1 && click(Map[target].Center_Coord());
    }
    // The two-seat F6 test saves after selecting and ordering the patrol.
    // The general production script restores stage 4. Do not send the ship
    // order a second time or restart its route from the saved position.
    if (Frame > 315 && stage == 4) {
        const auto* save = game::LanSave::current();
        if (!save || save->saved_frame() <= 315) return false;
        stage = 5;
    }
    // On the two coasts the boats start farther apart. Leave time to
    // reach the channel, turn and fire before the guest surrenders.
    if (Frame == (channel ? 600 : 465) && !host)
        return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
    return true;
}

// Hold both completed buildings across the two-seat F6 checkpoint. Neither
// panel remembers the last clicked button after relaunch, so select it again.
static bool defense_orders(int& stage, bool host)
{
    using events::push_key;
    if (!defenses() || products() != 8 || Frame > 640) return false;
    if (Frame == 4) {
        stage = 1;
        return base().mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame == 55) {
        stage = 2;
        return base().deployed && push_key(SDL_SCANCODE_6);
    }
    if (Frame == 63) {
        stage = 3;
        return push_key(SDL_SCANCODE_8);
    }
    if (stage == 3 && Frame < 280) {
        const auto s = state();
        if (s.offers[int(Item::watch)].phase == Phase::working &&
            s.offers[int(Item::power)].phase == Phase::working) stage = 4;
    }
    const Cell tower = host ? Cell(20, 18) : Cell(34, 37);
    const Cell plant = host ? Cell(19, 22) : Cell(37, 34);
    if (Frame == 405 || Frame == 455) {
        const bool first = Frame == 405;
        const Cell site = first ? tower : plant;
        return can_place(site.X, site.Y, first ? Item::watch : Item::power) && click(Map[site].Center_Coord());
    }
    if (Frame == 280 || Frame == 400 || Frame == 450 || Frame == 510) {
        const auto s = state();
        const auto& watch = s.offers[int(Item::watch)];
        const auto& power = s.offers[int(Item::power)];
        std::printf("sentry %d %d %d %d %d %d %d %d\n", Frame, int(watch.phase == Phase::ready),
                    int(power.phase == Phase::ready), watch.deployed, power.deployed, s.supply, s.drain, s.credits);
        if (stage != 4 || s.credits != Rule->MPMoney - 360) return false;
        if (Frame <= 400)
            return watch.phase == Phase::ready && power.phase == Phase::ready && !watch.deployed &&
                   !power.deployed && (Frame == 280 || push_key(SDL_SCANCODE_8));
        auto* b = Map[tower].Cell_Building();
        if (watch.deployed != 1 || !b || b->House != PlayerPtr || b->Class != BuildingTypes[5] ||
            !b->IsPowerOnline() || s.drain != 20) return false;
        if (Frame == 450)
            return !power.deployed && power.phase == Phase::ready && push_key(SDL_SCANCODE_6);
        auto* p = Map[plant].Cell_Building();
        stage = 5;
        return power.deployed == 1 && p && p->House == PlayerPtr && p->Class == BuildingTypes[4] &&
               s.ready == Item::none && s.supply == 300 && base().buildings == 3 && base(true).buildings == 3;
    }
    if (Frame == 520 && !host)
        return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
    return true;
}

// Move the starting force on both sides of the F6 checkpoint. The second
// selection must work in a new process, without any pre-save test state.
bool LanExercise::starting_orders(bool host)
{
    using events::push_key;
    const auto seats = game::LanLobby::get()->seats;
    const int count = Session.Options.UnitCount;
    if (!Frame) {
        for (int i = 0; i < seats.total(); ++i) {
            const auto army = base_at(i);
            if (!army.mobile || army.troops != count) return false;
        }
    }
    // Keep the computer players autonomous. The mixed exercise checks
    // their deployed yards and sends the human armies against them.
    if (seats.computers) return mixed_orders();
    if (Frame > 720) return false;
    if (Frame == 4 + seats.local) {
        stage = 1;
        return base().mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame == 80 || Frame == 405) {
        if (stage != (Frame == 80 ? 1 : 4)) return false;
        for (int i = 0; i < seats.count; ++i) {
            const auto army = base_at(i);
            if (!army.deployed || army.mobile || !army.troops) return false;
        }
        if (Frame == 80) stage = 2;
        return push_key(SDL_SCANCODE_A);
    }
    if (Frame == 85 || Frame == 410) {
        const auto own = base();
        ordered = CurrentObject.Count();
        if (!ordered || ordered > 10 || ordered != own.troops) return false;
        for (int i = 0; i < ordered; ++i) {
            auto* unit = CurrentObject[i];
            // A column can spend most of its first move turning. At frame
            // 460 its lead tank may still be inside the starting cell.
            const auto& pos = unit->PositionCoord;
            origins[i] = {unit->ID, pos.X, pos.Y};
        }
        if (Frame == 85) stage = 3;
        const int d = Frame == 85 ? 4 : -4;
        for (const Cell site : {Cell(own.x+d, own.y), Cell(own.x, own.y+d),
                                Cell(own.x-d, own.y), Cell(own.x, own.y-d)}) {
            if (!Map.Is_Valid(site) || !Map.In_Local_Radar(site, false)) continue;
            auto& tile = Map[site];
            if (!tile.Cell_Techno() && tile.Is_Clear_To_Move(SPEED_TRACK, false, false) &&
                click(tile.Center_Coord())) return true;
        }
        return false;
    }
    if (Frame == 160 || Frame == 460) {
        int moved = 0;
        for (int i = 0; i < CurrentObject.Count(); ++i) {
            auto* unit = CurrentObject[i];
            const auto& pos = unit->PositionCoord;
            for (int j = 0; j < ordered; ++j) {
                const auto& from = origins[j];
                if (unit->ID == from.id && (pos.X != from.x || pos.Y != from.y)) ++moved;
            }
        }
        std::printf("start-order %d %d %d %d\n", Frame, seats.local + 1, ordered, moved);
        if (!moved || stage != (Frame == 160 ? 3 : 4)) return false;
        stage = Frame == 160 ? 4 : 5;
    }
    const bool winner = seats.count == 2 ? host : game::teamed(game::team_code(), seats.local, seats.count - 1);
    if (!winner && Frame == 470 + 12 * seats.local)
        return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
    return true;
}

// The last human and any allies keep a workshop running and attack the
// computers. Use camera and selection orders, leaving the AIs autonomous.
bool LanExercise::mixed_orders()
{
    using events::push_key;
    const auto seats = game::LanLobby::get()->seats;
    const auto mine = base();
    if (Frame > 11000) return false;
    if (Frame == 4 + seats.local) {
        ++stage;
        return mine.mobile && push_key(SDL_SCANCODE_D);
    }
    if (Frame == 55 + seats.local) {
        ++stage;
        return mine.deployed && push_key(SDL_SCANCODE_2);
    }
    if (stage == 2 && state().ready == Item::workshop) {
        ++stage;
        return click_open_site(mine);
    }
    if (Frame == 200 + seats.local) {
        ++stage;
        return mine.buildings == 2 && push_key(SDL_SCANCODE_4);
    }
    if (Frame == 435) {
        for (int i = seats.count; i < seats.total(); ++i) {
            const auto ai = base_at(i);
            if (!ai.deployed || ai.buildings < 2) return false;
        }
        if (stage != 4 || !mine.troops) return false;
        ++stage;
    }
    if (stage >= 4 && Frame % 15 == 0) {
        const auto offer = state().offers[int(Item::vehicle)];
        if (offer.phase != Phase::locked && offer.count < 3 && !push_key(SDL_SCANCODE_4)) return false;
    }
    if (stage != 5 || Frame < 550) return true;
    if (!game::teamed(game::team_code(), seats.local, seats.count-1))
        return Frame != 620 || OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
    int enemy = seats.total();
    for (int seat = seats.count; seat < seats.total(); ++seat) {
        if (PlayerPtr->Is_Ally(Houses[seat])) continue;
        if (base_at(seat).buildings) { enemy = seat; break; }
        if (!Session.Options.ShortGame && enemy == seats.total() && game::has_forces(seat)) enemy = seat;
    }
    if (enemy == seats.total()) return true;
    if (camera != enemy) {
        camera = (camera + 1) % seats.total();
        return push_key(SDL_SCANCODE_TAB);
    }
    if (Frame % 60 == 29) return push_key(SDL_SCANCODE_A);
    if (Frame % 60 == 30 && CurrentObject.Count()) {
        for (int i = 0; i < Buildings.Count(); ++i) {
            auto* building = Buildings[i];
            if (building->House == Houses[enemy] && !building->IsInLimbo && building->Strength > 0 &&
                building->IsDiscoveredByPlayer && !Map.Is_Shrouded(building->Center_Coord()) &&
                !Map.Is_Fogged(building->Center_Coord())) return click(building->Center_Coord());
        }
        if (!Session.Options.ShortGame && !base_at(enemy).buildings) return attack_survivor(enemy);
        if (Rule->Shroud) return click(Scen->Get_Waypoint_Coord(enemy));
    }
    return true;
}

bool LanExercise::input(bool host, bool field)
{
    if (Frame == 10 && std::getenv("RA2_TRIAL_SIDEBAR") && !test_radar_tips("Tip:HomeBase", "Tip:NextBase"))
        return false;
    const auto seats = game::LanLobby::get()->seats;
    if (std::getenv("RA2_TEST_LAN_ALLY")) return !field && ally_orders(stage, seats);
    if (Session.Options.UnitCount > 0) {
        head = DoList.Get_Head();
        return starting_orders(host);
    }
    if (seats.count == 2 && seats.computers && field && naval() && landing_battle()) {
        if (Frame <= 315) return fleet_orders(stage, host, field);
        if (Frame > 6000) return false;
        const bool hit = landing_parties.attack(seats.count);
        if (host && stage == 5 && hit && !surrendered) {
            surrendered = true;
            return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
        }
        return true;
    }
    if (seats.computers) return mixed_orders();
    if (seats.count > 2) {
        if (stage < 5) group_shields = seats.count == 3 && flight() && shield().enabled();
        return group_orders(stage, seats, group_shields);
    }
    if (std::getenv("RA2_TEST_LAN_DEFENSES")) {
        head = DoList.Get_Head();
        return !field && defense_orders(stage, host);
    }
    if (!field && Session.Options.MCVRedeploy) {
        if (Frame == 230) {
            stage = 5;
            return host || OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
        }
        return move_yard();
    }
    if (engineers() && !field && !Rule->Shroud) {
        if (Frame == capture_save) {
            if (!base_at(1).deployed || base_at(0).troops != 1) return false;
            stage = 5;
        }
        return host ? capture_orders(&engineer_ready) : Frame != 4 || events::push_key(SDL_SCANCODE_D);
    }
    if (flight()) return air_orders(stage, host);
    if (naval() && (!field || landing_battle())) return fleet_orders(stage, host, field);
    using events::push_key;
    const auto own = base(), foe = base(true);
    const auto s = state();
    const auto cover = shield();
    const bool protect = !field && cover.enabled();
    const bool tools = !field && !Rule->Shroud && !protect;
    head = DoList.Get_Head();
    if (tools && !service(host)) return false;
    if (protect && !host) {
        if (Frame == 256) return push_key(SDL_SCANCODE_6);
        if (s.ready == Item::power) return click_open_site(own);
        auto* yard = Map[Cell(37, 37)].Cell_Building();
        if (defending < 0 && cover.ready && yard && yard->Strength < 400) {
            defending = Frame;
            return push_key(SDL_SCANCODE_F);
        }
        if (defending >= 0 && Frame == defending + 5)
            return cover.targeting && yard && click(yard->Center_Coord());
        if (defending >= 0 && Frame == defending + 35)
            return yard && yard->IsIronCurtained() && cover.blackout > 0;
    }
    if (Frame > (tools ? 2500 : 6000)) return false;
    if (stage >= 4 && host && Frame % 60 == 0 &&
        (tools ? Frame < 940 : own.troops < 6 && own.credits >= 200) &&
        !push_key(SDL_SCANCODE_4)) return false;
    switch (stage) {
    case 0:
        if (Frame == 4) {
            ++stage;
            return own.mobile && foe.mobile && push_key(SDL_SCANCODE_D);
        }
        break;
    case 1:
        if (Frame == 55) {
            ++stage;
            return own.deployed && foe.deployed && push_key(host ? SDL_SCANCODE_2 : SDL_SCANCODE_1);
        }
        break;
    case 2:
        if (s.ready != Item::none) {
            ++stage;
            if (field) return click_open_site(own);
            const Cell location = host ? Cell(20, 18) : Cell(34, 37);
            return can_place(location.X, location.Y) && click(Map[location].Center_Coord());
        }
        break;
    case 3:
        if (Frame == 240) {
            ++stage;
            return own.buildings == 2 && foe.buildings == 2 &&
                   push_key(host ? SDL_SCANCODE_4 : SDL_SCANCODE_3);
        }
        break;
    case 4:
        // The guest builds a small defensive force, the host keeps its
        // workshop running and clicks enemy buildings from the other base.
        if (Frame == 435) {
            ++stage;
            return own.troops && foe.troops && (((tools || protect) && !host) || push_key(SDL_SCANCODE_END));
        }
        break;
    case 5:
        if (!host || (!foe.buildings && Session.Options.ShortGame) || !own.troops) break;
        if (Frame % 60 == 29) return push_key(SDL_SCANCODE_A);
        if (Frame % 60 == 30) {
            // Vehicles can arrive one at a time on a large battlefield.
            // Engage the defending rifleman before destroying the buildings.
            if (!CurrentObject.Count()) return true;
            if (!foe.buildings) return attack_survivor(1);
            if (!tools) {
                for (int i = 0; i < Infantry.Count(); ++i) {
                    auto* guard = Infantry[i];
                    if (guard->House == Houses[1] && !guard->IsInLimbo && guard->Strength > 0 &&
                        guard->IsDiscoveredByPlayer && !Map.Is_Fogged(guard->Center_Coord()) &&
                        !Map.Is_Shrouded(guard->Center_Coord()) && click(guard->Center_Coord())) return true;
                }
            }
            for (int i = 0; i < Buildings.Count(); ++i) {
                auto* b = Buildings[i];
                if (b->House == Houses[1] && !b->IsInLimbo && b->Strength > 0 &&
                    b->IsDiscoveredByPlayer && !Map.Is_Shrouded(b->Center_Coord()) &&
                    !Map.Is_Fogged(b->Center_Coord())) return click(b->Center_Coord());
            }
            if (Rule->Shroud) return click(Scen->Get_Waypoint_Coord(1));
        }
        break;
    }
    return true;
}

void LanExercise::trace(bool host) const
{
    const auto seats = game::LanLobby::get()->seats;
    auto random = Scen->RandomNumber;
    if (flight()) {
        for (int i = 0; i < Aircraft.Count(); ++i) {
            auto* air = Aircraft[i];
            if (air->IsInLimbo || air->Strength <= 0) continue;
            const auto& p = air->PositionCoord;
            std::printf("air %d %d %d %d %d %d %d %d %d\n", Frame, air->House->HeapID, p.X, p.Y, p.Z,
                        air->HeightAGL, air->Ammo, air->Strength, int(air->Get_Mission()));
        }
    }
    if (seats.total() > 2) {
        if (group_shields) {
            std::printf("group-shield %d", Frame);
            for (int seat = 0; seat < seats.count; ++seat) {
                auto* yard = yard_of(seat);
                auto* owner = Houses[seat];
                std::printf(" %d %d %d %d", yard ? yard->IronCurtainTimer.Value() : 0,
                            owner->PowerBlackoutTimer.Value(), yard ? yard->Strength : 0, owner->Power);
            }
            std::puts("");
        }
        std::printf("group %d %u %d", Frame, DAT_00AC51FC, int(random()));
        for (int i = 0; i < seats.total(); ++i) {
            const auto b = base_at(i);
            std::printf(" %d %d %d", b.buildings, b.troops, b.credits);
        }
        std::puts("");
        std::fflush(stdout);
        return;
    }
    const auto red = base(!host), blue = base(host);
    std::printf("pair %d %u %d %d %d %d %d %d %d\n", Frame, DAT_00AC51FC, int(random()),
                red.buildings, red.troops, red.credits, blue.buildings, blue.troops, blue.credits);
    if (engineers()) {
        auto* yard = Map[Cell(37, 37)].Cell_Building();
        std::printf("yard %d %d %d\n", Frame, yard ? yard->House->HeapID : -1, yard ? yard->Strength : 0);
    }
    if (naval()) {
        for (int i = 0; i < Units.Count(); ++i) {
            auto* ship = Units[i];
            if (!ship->Class->Naval || ship->IsInLimbo || ship->Strength <= 0) continue;
            std::printf("boat %d %d %d %d %d\n", Frame, ship->House->HeapID, ship->PositionCoord.X,
                        ship->PositionCoord.Y, ship->Strength);
        }
    }
    if (flight() || engineers() || naval()) { std::fflush(stdout); return; }
    if (shield().enabled()) {
        auto* yard = Map[Cell(37, 37)].Cell_Building();
        if (yard && yard->IsIronCurtained())
            std::printf("cover %d %d %d %d\n", Frame, yard->IronCurtainTimer.Value(),
                        yard->House->PowerBlackoutTimer.Value(), yard->Strength);
    }
    // Commands may arrive in different orders. Match the sender order
    // used by Execute_DoList, and record only commands already executed.
    for (int sender = 0; sender < 2; ++sender) {
        for (int i = head; i != DoList.Get_Tail(); i = (i + 1) & (MAX_EVENTS * 128 - 1)) {
            auto& event = DoList.Get_Array()[i];
            if (!event.IsExecuted || event.Frame != Frame - 1 || event.ID != sender) continue;
            if (event.Type == EventClass::ARCHIVE) {
                std::printf("service %d %d rally %d %d\n", Frame, sender, event.Data.NavCom.Whom.Encode(),
                            event.Data.NavCom.Where.Encode());
            } else if (event.Type == EventClass::SELL || event.Type == EventClass::REPAIR) {
                const char* action = event.Type == EventClass::SELL ? "sell" : "repair";
                std::printf("service %d %d %s %d\n", Frame, sender, action, event.Data.Target.Whom.Encode());
            }
        }
    }
    std::fflush(stdout);
}
}
