// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_shields.h"
#include "production_mission_test.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "rules.h"
#include "_rect.h"
#include "_tactica.h"
#include "conquer.h"
#include "house.h"
#include "building.h"
#include "builtype.h"
#include "cell.h"
#include "session.h"
#include "tactical.h"
#include "super.h"
#include "suprtype.h"
#include <cstdio>

namespace ra2::factory {
namespace {
Shield cover_for(HouseClass* owner)
{
    if (!owner) return {};
    for (int i = 0; i < owner->SuperWeapon.Count(); ++i) {
        auto* weapon = owner->SuperWeapon[i];
        if (weapon && weapon->Class && weapon->Class->Type == SUPER_FORCE_SHIELD)
            return {i, weapon->Is_Present(), weapon->Is_Present() && weapon->Can_Place(),
                    owner == PlayerPtr && Map.IsTargettingMode == i, weapon->Control.Value(),
                    owner->PowerBlackoutTimer.Value()};
    }
    return {};
}
}

Shield shield()
{
    return cover_for(PlayerPtr);
}

void choose_shield_targets()
{
    // Expert_AI runs roughly every seven seconds. Supply a defensive cell
    // just before it thinks. Keep the charge, blackout and launch in SuperClass.
    for (int seat = 0; seat < Session.MaxPlayers && seat < Houses.Count(); ++seat) {
        auto* cpu = Houses[seat];
        if (!cpu || cpu->IsDefeated || cpu->Is_Human_Player() || cpu->AITimer.Value() > 1 ||
            cpu->LATime <= 0 || Frame < cpu->LATime || Frame - cpu->LATime > 120 ||
            cpu->LAEnemy < 0 || cpu->LAEnemy >= Session.MaxPlayers || cpu->Is_Ally(cpu->LAEnemy) ||
            !cover_for(cpu).ready) continue;
        // Take_Damage records the latest attacker on both the house and the
        // individual building. Prefer the weakest victim, breaking ties by cell.
        BuildingClass* best = nullptr;
        Cell target = CELL_NONE;
        for (int i = 0; i < cpu->Buildings.Count(); ++i) {
            auto* b = cpu->Buildings[i];
            if (!b || b->House != cpu || !b->IsActive || b->IsInLimbo || b->Strength <= 0 ||
                b->Strength >= b->Class->MaxStrength || b->WhoLastHurtMe != cpu->LAEnemy ||
                b->IsIronCurtained() || b->Get_Mission() == MISSION_DECONSTRUCTION ||
                b->MissionQueue == MISSION_DECONSTRUCTION) continue;
            const Cell cell = b->Center_Coord().As_Cell();
            if (!best || b->Strength < best->Strength ||
                (b->Strength == best->Strength && (cell.Y < target.Y || (cell.Y == target.Y && cell.X < target.X)))) {
                best = b;
                target = cell;
            }
        }
        if (best) cpu->Set_Preferred_Defensive_Cell(target);
    }
}

bool AIShieldExercise::input(bool paused, int saved)
{
    using events::push_key;
    if (Frame > 1250 || !PlayerPtr || Houses.Count() < 2 || !Rule->C4Warhead) return false;
    if (!stage) {
        if (Frame != 4) return true;
        ++stage;
        return push_key(SDL_SCANCODE_D);
    }
    // F9 replaces every house and building. Always find both yards afresh.
    auto* cpu = Houses[0] == PlayerPtr ? Houses[1] : Houses[0];
    if (!cpu || cpu->Is_Human_Player() || cpu->Is_Ally(PlayerPtr)) return false;
    if (!cpu->ConYards.Count() || !PlayerPtr->ConYards.Count()) return stage == 1 && Frame < 160;
    auto* yard = cpu->ConYards[0];
    auto* home = PlayerPtr->ConYards[0];
    const auto cover = cover_for(cpu);
    if (!yard || !home || !cover.enabled() || home->IsIronCurtained() || PlayerPtr->PowerBlackoutTimer.Value() > 0)
        return false;
    // Apply two identical TestImpact hits through the building's real damage
    // handler. Never force damage past the shield or order the CPU to fire.
    const auto strike = [&] {
        const int before = yard->Strength;
        int damage = 64;
        yard->Take_Damage(damage, 0, Rule->C4Warhead, home);
        return before - yard->Strength;
    };
    switch (stage) {
    case 1:
        if (!cover.ready || cpu->AITimer.Value() > 2) break;
        if (cpu->Power <= 0 || cover.blackout > 0 || yard->IsIronCurtained() || strike() <= 0) return false;
        hit = Frame;
        std::printf("ra2: AI yard hit at frame %d, HP %d, power %d\n", hit, yard->Strength, cpu->Power);
        ++stage;
        break;
    case 2:
        if (Frame > hit + 120) return false;
        if (!yard->IsIronCurtained() || cpu->Power != 0) break;
        remaining = yard->IronCurtainTimer.Value();
        outage = cover.blackout;
        charge = cover.recharge;
        if (!cover.present || cpu->SuperWeapon[cover.slot]->Is_Ready() || charge <= 0 ||
            remaining <= 0 || outage <= remaining || !yard->ForceShielded || strike() != 0) return false;
        std::printf("ra2: AI protected at frame %d, shield %d, blackout %d, recharge %d\n",
                    int(Frame), remaining, outage, charge);
        ++stage;
        return push_key(SDL_SCANCODE_F5);
    case 3:
        if (Frame < saved + 10) break;
        ++stage;
        return saved >= hit && push_key(SDL_SCANCODE_F9);
    case 4:
        ++stage;
        return paused && Frame == saved && yard->IsIronCurtained() && yard->IronCurtainTimer.Value() == remaining &&
               cover.present && !cover.ready && cover.recharge == charge && cover.blackout == outage &&
               cpu->Power == 0 && push_key(SDL_SCANCODE_SPACE);
    case 5:
        if (Frame < saved + remaining + 2) break;
        ++stage;
        return !yard->IsIronCurtained() && cover.blackout > 0 && !cover.ready && cpu->Power == 0;
    case 6:
        if (cover.blackout > 0 || cpu->Power <= 0) break;
        ++stage;
        return cover.present && !cover.ready && cover.recharge > 0 && push_key(SDL_SCANCODE_F12);
    default: return false;
    }
    return true;
}

const char* aim_shield()
{
    const auto s = shield();
    if (s.targeting) {
        Map.IsTargettingMode = SUPER_NONE;
        return nullptr;
    }
    if (!s.present) return "BUILD A POWER PLANT";
    if (!s.ready) return "SHIELD NOT READY";

    // Enter the original sidebar's targeting mode. The map checks the
    // target and queues SPECIAL_PLACE for local, recorded and LAN games.
    Map.PendingObjectPtr = nullptr;
    Map.PendingObject = nullptr;
    Map.PendingHouse = HOUSE_NONE;
    Map.Set_Cursor_Shape(nullptr);
    Map.Repair_Mode_Control(0);
    Map.Sell_Mode_Control(0);
    Map.IsPowerMode = false;
    Map.IsWaypointMode = false;
    Map.PlaceBeaconMode = false;
    Map.IsTargettingMode = SuperWeaponType(s.slot);
    Unselect_All();
    return nullptr;
}

bool ShieldExercise::input(bool paused, int saved)
{
    using events::push_key;
    const auto s = state();
    const auto cover = shield();
    const Cell site(15, 15);
    auto* hub = Map[Cell(16, 18)].Cell_Building();
    auto* power = Map[site].Cell_Building();
    if (!hub || !cover.enabled() || s.frame > 850) return false;
    const auto next = [&] { ++stage; frame = s.frame; };
    const auto button = [] { return events::push_click(SDL_Point{VisibleRect.Width - 33, 490}); };
    const auto click = [](const Coord& where, Uint8 which = SDL_BUTTON_LEFT) {
        Point2D p;
        return TacticalMap->Coord_To_Pixel(where, p) &&
               events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y}, which);
    };
    switch (stage) {
    case 0: if (s.frame == 4) {
        next();
        return !cover.present && !cover.targeting && push_key(SDL_SCANCODE_F);
    } break;
    case 1: next(); return !cover.targeting && push_key(SDL_SCANCODE_6);
    case 2: if (s.ready == Item::power) { next(); return click(Map[site].Center_Coord()); } break;
    case 3: if (cover.present) { next(); return power && !cover.ready && cover.recharge > 0 && button(); } break;
    case 4: if (cover.targeting) return false;
        if (cover.ready) { next(); return s.supply == 300 && push_key(SDL_SCANCODE_F); }
        break;
    case 5: next(); return cover.targeting && click(Map[Cell(21, 21)].Center_Coord());
    case 6: if (s.frame >= frame + 4) {
        next();
        return cover.ready && !hub->IsIronCurtained() && click(hub->Center_Coord(), SDL_BUTTON_RIGHT);
    } break;
    case 7: if (s.frame >= frame + 4) { next(); return !cover.targeting && cover.ready && button(); } break;
    case 8: next(); return cover.targeting && events::push_click(SDL_Point{VisibleRect.Width - 146, 490});
    case 9: next(); return Map.IsRepairMode && !cover.targeting && push_key(SDL_SCANCODE_F);
    case 10: next(); return !Map.IsRepairMode && cover.targeting && click(hub->Center_Coord());
    case 11: if (s.frame >= frame + 10) {
        next();
        remaining = hub->IronCurtainTimer.Value();
        outage = cover.blackout;
        return remaining > 0 && outage > remaining && power && power->IsIronCurtained() && s.supply == 0 &&
               !cover.targeting && !cover.ready && push_key(SDL_SCANCODE_F5);
    } break;
    case 12: if (s.frame >= frame + 110) {
        next();
        return !hub->IsIronCurtained() && cover.blackout > 0 && push_key(SDL_SCANCODE_F9);
    } break;
    case 13:
        next();
        return s.frame == saved && paused && hub->IronCurtainTimer.Value() == remaining &&
               cover.blackout == outage && hub->IsIronCurtained() && push_key(SDL_SCANCODE_SPACE);
    case 14: if (s.frame >= frame + remaining + 2) {
        next();
        return !hub->IsIronCurtained() && !cover.ready && cover.blackout > 0 && s.supply == 0;
    } break;
    case 15: if (s.supply > 0) {
        next();
        return s.supply == 300 && cover.blackout <= 0 && !cover.ready && push_key(SDL_SCANCODE_F);
    } break;
    case 16: if (cover.targeting) return false;
        if (cover.ready) { next(); return button(); }
        break;
    case 17: next(); return cover.targeting && click(hub->Center_Coord());
    case 18: if (hub->IsIronCurtained()) { next(); return !cover.ready && push_key(SDL_SCANCODE_R); } break;
    case 19: if (s.frame == 4) {
        next();
        return !cover.present && !cover.targeting && !hub->IsIronCurtained() && !power && push_key(SDL_SCANCODE_F12);
    } break;
    default: return false;
    }
    return true;
}
}
