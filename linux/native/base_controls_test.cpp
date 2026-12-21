// SPDX-License-Identifier: GPL-3.0-or-later
// Run the same keyboard and mouse orders as a player using the side panel.
#include "base_controls_test.h"
#include "engine_skirmish.h"
#include "trial_sidebar.h"
#include "trial_engineer.h"
#include "factory_panel.h"
#include "base_mission_test.h"
#include "lan_mission_test.h"
#include "aircraft.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "ground.hh"
#include "overlay.hh"
#include "ramp.hh"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "rules.h"
#include "scenario.h"
#include "unit.h"
#include "anim.h"
#include "animtype.h"
#include "cell.h"
#include "terrain.h"
#include "builtype.h"
#include "infantry.h"
#include "infatype.h"
#include "unittype.h"
#include <cstdlib>
#include "_rect.h"
#include "_tactica.h"
#include "tactical.h"
#include "house.h"
#include "building.h"
#include "session.h"
#include "event.h"
#include "queue.h"
#include <cstring>

extern Rect BriefingButtonRect;

namespace ra2::factory {
namespace {
bool click(const Coord &where)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(where, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y});
}

// Use the real SDL queue and the same tactical pixels for a click,
// a drag spanning several game frames and a drag between two frames.
bool select_vehicle(int frame)
{
    Point2D p;
    if (!TacticalMap->Coord_To_Pixel(Scen->Get_Waypoint_Coord(trial::start_point(0)), p)) return false;
    p += TacticalRect.Top_Left();
    auto pointer = [&](Uint32 type, int dx, int dy, Uint8 button = SDL_BUTTON_LEFT) {
        float x, y;
        if (!window::to_window(p.X + dx, p.Y + dy, &x, &y)) return false;
        SDL_Event e{};
        e.type = type;
        auto* w = SDL_GetKeyboardFocus();
        const auto id = w ? SDL_GetWindowID(w) : 0;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            e.motion.windowID = id;
            e.motion.x = x;
            e.motion.y = y;
            e.motion.state = SDL_BUTTON_LMASK;
        } else {
            e.button.windowID = id;
            e.button.x = x;
            e.button.y = y;
            e.button.button = button;
            e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.clicks = 1;
        }
        return SDL_PushEvent(&e);
    };
    constexpr auto down = SDL_EVENT_MOUSE_BUTTON_DOWN, up = SDL_EVENT_MOUSE_BUTTON_UP;
    constexpr auto move = SDL_EVENT_MOUSE_MOTION;
    switch (frame) {
    case 4: return pointer(down, 0, 0) && pointer(up, 1, 0);
    case 6:
    case 15:
        return !window::game_key_held(VK_LBUTTON) && CurrentObject.Count() == 1 &&
               events::push_click(SDL_Point{p.X, p.Y}, SDL_BUTTON_RIGHT);
    case 7: {
        if (Session.MaxPlayers != 2) break;
        // Leave HOME (or the production panel) pressed while switching
        // windows. Releases outside the game must not end the next drag.
        const bool sidebar = std::getenv("RA2_TRIAL_SIDEBAR");
        const auto& r = BriefingButtonRect;
        const int dx = (sidebar ? TacticalRect.Width + r.X + r.Width / 2 : VisibleRect.Width - 40) - p.X;
        const int dy = (sidebar ? r.Y + r.Height / 2 : 32) - p.Y;
        if (!pointer(down, dx, dy) || (!sidebar && !pointer(down, dx, dy, SDL_BUTTON_RIGHT)) ||
            !events::push_key_state(SDL_SCANCODE_LCTRL, true, SDL_KMOD_CTRL)) return false;
        SDL_Event focus{};
        focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
        if (!SDL_PushEvent(&focus) || !pointer(up, dx, dy) ||
            (!sidebar && !pointer(up, dx, dy, SDL_BUTTON_RIGHT))) return false;
        focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
        return SDL_PushEvent(&focus);
    }
    case 8: return !window::game_key_held(VK_CONTROL) && !CurrentObject.Count() && pointer(down, -58, -37);
    case 9: return window::game_key_held(VK_LBUTTON) && pointer(move, -25, -18);
    case 10: return pointer(move, 20, 15);
    case 11: return pointer(move, 58, 37);
    case 13: return pointer(up, 58, 37);
    case 17:
        return !window::game_key_held(VK_RBUTTON) && !CurrentObject.Count() && pointer(down, 58, 37) &&
               pointer(move, -58, -37) && pointer(up, -58, -37);
    case 19: return CurrentObject.Count() == 1;
    }
    return true;
}

bool attack(int seat)
{
    const auto goal = Scen->Get_Waypoint_Coord(trial::start_point(seat));
    if (Rule->Shroud && Map.Is_Shrouded(goal)) return CurrentObject.Count() && click(goal);
    for (int i = 0; i < Buildings.Count(); ++i) {
        auto *b = Buildings[i];
        if (b->House == Houses[seat] && !b->IsInLimbo && b->Strength > 0 &&
            (!Rule->Shroud || b->IsDiscoveredByPlayer))
            return b->IsDiscoveredByPlayer && CurrentObject.Count() > 0 && click(b->Center_Coord());
    }
    return Session.Options.ShortGame || attack_survivor(seat);
}
} // namespace

bool attack_keys(bool held)
{
    using events::push_key_state;
    if (held)
        return push_key_state(SDL_SCANCODE_LCTRL, true, SDL_KMOD_LCTRL) &&
               push_key_state(SDL_SCANCODE_LSHIFT, true, SDL_KMOD_LSHIFT | SDL_KMOD_LCTRL);
    return push_key_state(SDL_SCANCODE_LSHIFT, false, SDL_KMOD_LCTRL) &&
           push_key_state(SDL_SCANCODE_LCTRL, false);
}

bool attack_move_active()
{
    int advancing = 0;
    for (int i = 0; i < Units.Count(); ++i)
        if (Units[i]->House == PlayerPtr && Units[i]->MegaMissionIsAttackMove()) ++advancing;
    for (int i = 0; i < Infantry.Count(); ++i)
        if (Infantry[i]->House == PlayerPtr && Infantry[i]->MegaMissionIsAttackMove()) ++advancing;
    std::printf("ra2: %d units on attack move at frame %d\n", advancing, Frame);
    return advancing > 0;
}

// Keep the exercise moving once the yard and all other buildings have
// fallen. A harvester counts for victory even though A never selects one.
bool attack_survivor(int seat)
{
    auto target = [seat](const auto& objects) -> TechnoClass* {
        for (int i = 0; i < objects.Count(); ++i) {
            auto *unit = objects[i];
            if (unit->House != Houses[seat] || unit->IsInLimbo || !unit->IsActive ||
                !unit->IsDiscoveredByPlayer || unit->Strength <= 0) continue;
            const auto pos = unit->Center_Coord();
            if (!Map.Is_Shrouded(pos) && (!Scen->Special.IsFogOfWar || !Map.Is_Fogged(pos)))
                return unit;
        }
        return nullptr;
    };
    if (!CurrentObject.Count()) return true;
    auto *unit = target(Units);
    if (!unit) unit = target(Infantry);
    if (!unit) unit = target(Aircraft);
    if (!unit) return true;
    const auto pos = unit->Center_Coord();
    Point2D p;
    if (!TacticalMap->Coord_To_Pixel(pos, p) || p.X < 0 || p.Y < 0 ||
        p.X >= VisibleRect.Width - 176 - TacticalRect.X || p.Y >= TacticalRect.Height) {
        TacticalMap->Set_Tactical_Position(pos);
        return true;
    }
    return click(pos);
}

// Collection and replacement happen in CellClass::Goodie_Check. Find
// a real crate from the random starting layout and drive the first MCV
// over it using the same window messages as a human player.
bool CrateExercise::input(bool network, bool host)
{
    using events::push_key;
    auto inspect = [&](bool first) {
        int closest = 0x7fffffff, count = 0, afloat = 0;
        const auto start = Scen->Get_Waypoint_Coord(trial::start_point(0)).As_Cell();
        for (int v = 1; v <= 2*Map.PlayRect.Height; ++v) {
            for (int u = 0; u < Map.PlayRect.Width; ++u) {
                const Cell cell = Map.PlayRect_To_Cell(Cell(u, v));
                if (!Map.In_Radar(cell) || !Map.Is_Valid(cell)) continue;
                const auto& tile = Map[cell];
                if (tile.Overlay == OVERLAY_WATER_CRATE) ++afloat;
                else if (tile.Overlay != OVERLAY_WOOD_CRATE) continue;
                ++count;
                const int dx = cell.X - start.X, dy = cell.Y - start.Y;
                if (first && tile.Overlay == OVERLAY_WOOD_CRATE && dx*dx + dy*dy < closest) {
                    x = cell.X;
                    y = cell.Y;
                    closest = dx*dx + dy*dy;
                }
            }
        }
        std::printf("ra2: crates %d (%d floating), target %d,%d at %d\n", count, afloat, x, y, Frame);
        return count;
    };
    if (Frame == 4) {
        initial = inspect(true);
        stage = 1;
        const auto b = base();
        if (!x || initial != Rule->CrateMinimum || !b.mobile) return false;
        return host ? click(Map[Cell(b.x, b.y)].Center_Coord()) : push_key(SDL_SCANCODE_D);
    }
    if (Frame < 5) return true;
    const Cell target(x, y);
    if (host && Frame == 9) {
        if (CurrentObject.Count() != 1) return false;
        TacticalMap->Set_Tactical_Position(Map[target].Center_Coord());
    }
    if (host && Frame == 14) return click(Map[target].Center_Coord());
    if (stage == 1 && Map[target].Overlay != OVERLAY_WOOD_CRATE) {
        stage = 2;
        const auto b = base_at(0);
        std::printf("ra2: pickup at frame %d MCV %d,%d credits %d\n", Frame, b.x, b.y, b.credits);
        // Start_Driver collects the crate as the unit enters the final
        // track segment, before its centre crosses into the target cell.
        if (!b.mobile || std::abs(b.x - x) > 1 || std::abs(b.y - y) > 1 ||
            inspect(false) != initial) return false;
        bool shown = false;
        for (int i = 0; i < Anims.Count(); ++i) {
            auto* type = Anims[i]->Type;
            if (type && !std::strncmp(type->Name(), "GR", 2)) {
                std::printf("ra2: crate reward %s\n", type->Name());
                shown = true;
            }
        }
        if (!shown) return false;
    }
    if (Frame == 410) {
        const auto vehicle = base_at(0);
        if (stage != 2 || vehicle.x != x || vehicle.y != y) return false;
        stage = 3;
        if (!network) return push_key(SDL_SCANCODE_F12);
        if (!host) return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT));
    }
    return Frame < 500;
}

bool crate_disk_state()
{
    const auto b = base();
    if (!b.mobile) return false;
    std::printf(" crates");
    int count = 0;
    for (int v = 1; v <= 2 * Map.PlayRect.Height; ++v) {
        for (int u = 0; u < Map.PlayRect.Width; ++u) {
            const Cell c = Map.PlayRect_To_Cell(Cell(u, v));
            if (!Map.Is_Valid(c) || !Map.In_Radar(c)) continue;
            const auto tile = Map[c].Overlay;
            if (tile == OVERLAY_WATER_CRATE || tile == OVERLAY_WOOD_CRATE) {
                std::printf(" %d,%d", c.X, c.Y);
                ++count;
            }
        }
    }
    std::printf(" cash %d", b.credits);
    return count == Rule->CrateMinimum;
}

// Select the deployed yard, move it as a vehicle and deploy at the
// destination. Use only local player input so both orders enter replays.
bool move_yard(const Harbor* coast)
{
    using events::push_key;
    const auto b = base();
    const int n = trial::start_point(PlayerPtr->HeapID);
    auto start = Scen->Get_Waypoint_Coord(n).As_Cell();
    const Cell goal = coast ? Cell(coast->base_x, coast->base_y) : Cell(start.X + (n == 1 ? -4 : 4), start.Y);
    const int deploy = coast ? harbor_deployment : 162;
    if (Frame == 4) return b.mobile && push_key(SDL_SCANCODE_D);
    if (Frame == 50) {
        auto* yard = Map[start].Cell_Building();
        return b.deployed && yard && yard->Class->UndeploysInto && click(yard->Center_Coord());
    }
    if (Frame == 54 && coast) return push_key(SDL_SCANCODE_F4);
    if (Frame == 58) {
        auto* yard = Map[start].Cell_Building();
        return yard && yard->IsSelected && click(Map[goal].Center_Coord());
    }
    if (Frame == deploy)
        return b.mobile && !b.buildings && b.x == goal.X && b.y == goal.Y && push_key(SDL_SCANCODE_D);
    if (Frame == deploy + 59) {
        if (!b.deployed || b.mobile || b.buildings != 1 || !Map[goal].Cell_Building() ||
            Map[start].Cell_Building() || b.credits != Rule->MPMoney) return false;
        std::printf("ra2: yard moved from %d,%d to %d,%d, credits %d, short game %d\n",
                    start.X, start.Y, goal.X, goal.Y, b.credits, int(Session.Options.ShortGame));
    }
    return Frame < deploy + 168;
}

// Move the construction vehicle before deploying. The old starting area
// should remain explored but be dim in a game with fog of war.
bool BaseExercise::explore(bool paused, int saved)
{
    using events::push_key;
    int enemy_slot = 1;
    while (enemy_slot < Session.MaxPlayers && PlayerPtr->Is_Ally(Houses[enemy_slot])) ++enemy_slot;
    if (enemy_slot >= Session.MaxPlayers) return false;
    const Coord home = Scen->Get_Waypoint_Coord(trial::start_point(0)), foe = Scen->Get_Waypoint_Coord(trial::start_point(enemy_slot));
    const int target = (Session.MaxPlayers > 4 ? 37 : 25) + (Session.Options.UnitCount ? 2 : 0);
    const Coord goal = Map[Cell(target, target)].Center_Coord();
    auto visible = [](const Coord& where) {
        return !Map.Is_Shrouded(where) && (!Scen->Special.IsFogOfWar || !Map.Is_Fogged(where));
    };
    auto explored = [&] {
        return visible(goal) && !Map.Is_Shrouded(home) &&
               // Starting guards stay at the old base when only the yard moves.
               (!Rule->FogOfWar || bool(Map.Is_Fogged(home)) == (Session.Options.UnitCount == 0)) &&
               Map.Is_Shrouded(foe);
    };
    if (Frame > 600) {
        std::fprintf(stderr, "ra2: exploration step %d, base %d %d, goal visible %d, home shroud %d fog %d, enemy %d shroud %d\n",
                     exploration, base().x, base().y, visible(goal), Map.Is_Shrouded(home),
                     Map.Is_Fogged(home), enemy_slot, Map.Is_Shrouded(foe));
        return false;
    }
    switch (exploration) {
    case 0: if (Frame == 4) {
        ++exploration;
        return Scen->Special.IsFogOfWar == Rule->FogOfWar && visible(home) &&
               Map.Is_Shrouded(goal) && Map.Is_Shrouded(foe) && click(home);
    } break;
    case 1: if (Frame == 10) {
        ++exploration;
        return CurrentObject.Count() == 1 && click(goal);
    } break;
    case 2: if (base().x == target && base().y == target && explored()) {
        ++exploration;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 3: if (Frame == saved + 10) { ++exploration; return push_key(SDL_SCANCODE_F9); } break;
    case 4:
        ++exploration;
        if (!paused || saved != Frame || !explored()) return false;
        std::printf("ra2: exploration, %s and visibility after reload OK at frame %d\n",
                    Rule->FogOfWar ? "fog" : "shroud", Frame);
        return push_key(SDL_SCANCODE_R);
    }
    return true;
}

bool BaseExercise::input(bool paused, int saved, const char *outcome)
{
    if (Session.Options.MCVRedeploy && Session.MaxPlayers == 2) {
        if (Frame == 230) {
            stage = 12;
            return events::push_key(SDL_SCANCODE_F12);
        }
        return move_yard();
    }
    if (Rule->Shroud && exploration != 5) return explore(paused, saved);
    using events::push_key;
    const auto s = state();
    const auto owner = base(), enemy = base(true);
    const int opponents = Session.MaxPlayers - 1;
    const Cell spawn = Scen->Get_Waypoint_Coord(trial::start_point(0)).As_Cell();
    if (s.frame > 2800 * opponents + (Session.Options.UnitCount ? 2000 : 0)) return false;
    if (std::getenv("RA2_TRIAL_SIDEBAR") && opponents == 1) {
        if (stage == 1 && s.frame >= 39 && s.frame <= 41 && !test_icon_tip(s.frame - 39)) return false;
        if (stage == 8 && s.frame >= 570 && s.frame <= 572 && !test_icon_tip(s.frame - 570)) return false;
    }
    // Defend the yard during the attack, using the independent queue
    // while the vehicle factory is still under construction.
    if (defenses() && !paused) {
        if (s.frame == 56 && !order(Item::watch)) return false;
        if (s.frame == 168 && !place(spawn.X + 2, spawn.Y + 3, Item::watch)) {
            if (!Session.Options.UnitCount) return false;
            bool placed = false;
            for (int x = spawn.X - 3; x <= spawn.X + 3 && !placed; ++x)
                for (int y = spawn.Y - 3; y <= spawn.Y + 3 && !placed; ++y)
                    placed = place(x, y, Item::watch);
            if (!placed) return false;
        }
    }
    if (opponents > 1 && stage <= 10 && s.frame >= 530) {
        for (int seat = 1; seat <= opponents; ++seat) {
            const auto cpu = base_at(seat);
            const int bit = 1 << (seat - 1);
            const int target = Houses[seat]->Enemy;
            if (Scen->TeamsPresent && target >= 0 && target < Session.MaxPlayers &&
                Houses[seat]->Is_Ally(Houses[target])) {
                std::fprintf(stderr, "ra2: computer %d targets allied seat %d at frame %d\n", seat, target, Frame);
                return false;
            }
            if (cpu.troops && !(armies_seen & bit)) {
                armies_seen |= bit;
                std::printf("ra2: computer %d fielded an army by frame %d\n", seat, s.frame);
            }
        }
    }
    if (outcome) {
        if (stage != 10 || std::strcmp(outcome, "TRIAL WON") || enemy.buildings ||
            (Session.Options.ShortGame ? !owner.buildings : !owner.buildings && !owner.troops && !owner.mobile) ||
            (opponents > 1 && armies_seen != (1 << opponents) - 1)) return false;
        if (!Session.Options.ShortGame) {
            for (int seat = 1; seat <= opponents; ++seat)
                if (!PlayerPtr->Is_Ally(Houses[seat]) && game::has_forces(seat)) return false;
        }
        ++stage;
        return push_key(SDL_SCANCODE_R);
    }
    // Train a mixed force, keeping the workshop and barracks busy as
    // reinforcements walk to the target. No orders go to the computer.
    const auto train = [&](Item item, int until, SDL_Scancode key) {
        const auto &q = s.offers[int(item)];
        // On the larger skirmish field even two opponents can be a long march apart.
        if (Session.Options.UnitCount || trial::configured_battle()) until += 1400;
        return s.frame >= until || q.phase == Phase::locked || q.count >= 3 || push_key(key);
    };
    if (stage >= 3 && stage <= 10 && !paused && s.frame % 8 == 0 &&
        (!train(Item::infantry, 940 * opponents, SDL_SCANCODE_3) ||
         !train(Item::vehicle, 1030 * opponents, SDL_SCANCODE_4)))
        return false;
    switch (stage) {
    case 0: if (s.frame == 4) {
        ++stage;
        for (int seat = 0; seat <= opponents; ++seat) {
            const auto at = base_at(seat);
            if (!at.mobile || at.troops != Session.Options.UnitCount) return false;
        }
        return (!Rule->Shroud || Map.Is_Shrouded(Scen->Get_Waypoint_Coord(trial::start_point(1)))) && push_key(SDL_SCANCODE_D);
    } break;
    case 1: if (s.frame == 45) {
        ++stage;
        return owner.deployed && enemy.deployed && push_key(SDL_SCANCODE_2);
    } break;
    case 2: if (s.ready == Item::workshop) {
        ++stage;
        if ((Session.Options.UnitCount || trial::configured_battle()) && !can_place(spawn.X + 3, spawn.Y - 1))
            return click_open_site(owner);
        return click(Cell(spawn.X + 3, spawn.Y - 1).As_Coord());
    } break;
    case 3: if (s.frame == 191) {
        ++stage;
        return owner.buildings == 2 + int(defenses()) && push_key(SDL_SCANCODE_1);
    } break;
    case 4: if (s.ready == Item::barracks) {
        ++stage;
        if ((Session.Options.UnitCount || trial::configured_battle()) && !can_place(spawn.X - 3, spawn.Y))
            return click_open_site(owner);
        return click(Cell(spawn.X - 3, spawn.Y).As_Coord());
    } break;
    case 5:
        // On a crowded start the computer can destroy a completed building
        // before the quick save. Check both production lines while they exist.
        switch (s.frame) {
        case 270: return owner.buildings == 3 + int(defenses());
        case 497: return push_key(SDL_SCANCODE_A);
        // push_group releases the modifier before the number. The game
        // must get the key-up and the panel must not place a '1' order.
        case 498:
            group_size = CurrentObject.Count();
            return group_size > 1 && events::push_group(SDL_SCANCODE_1, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL);
        case 501: return !window::game_key_held('1') && events::push_click(SDL_Point{310, 235}, SDL_BUTTON_RIGHT);
        case 503: return !CurrentObject.Count() && events::push_group(SDL_SCANCODE_1, SDL_SCANCODE_LALT, SDL_KMOD_ALT);
        case 506:
            return !window::game_key_held('1') && CurrentObject.Count() == group_size &&
                   s.offers[int(Item::barracks)].phase == Phase::available;
        case 530:
            ++stage;
            for (int seat = 1; seat <= opponents; ++seat) {
                const auto cpu = base_at(seat);
                std::printf("ra2: computer %d, buildings %d, army %d, credits %d\n",
                            seat, cpu.buildings, cpu.troops, cpu.credits);
                if (!cpu.deployed || cpu.buildings < 3 || (opponents == 1 && !cpu.troops) || cpu.credits >= Rule->MPMoney * 2)
                    return false;
            }
            const bool built = Session.Options.UnitCount ? owner.buildings > 0 : owner.buildings == 3 + int(defenses());
            return built && (opponents != 1 || enemy.buildings == 5 + int(defenses())) &&
                   owner.troops > 1 && push_key(SDL_SCANCODE_F5);
        }
        break;
    case 6: if (s.frame == 560) {
        ++stage;
        return saved == 530 && push_key(SDL_SCANCODE_F9);
    } break;
    case 7: ++stage; return paused && saved == s.frame && push_key(SDL_SCANCODE_SPACE);
    case 8: if (s.frame == 595) { ++stage; return push_key(SDL_SCANCODE_TAB); } break;
    case 9: if (s.frame == 599) { ++stage; return push_key(SDL_SCANCODE_A); } break;
    case 10:
        if (Session.Options.UnitCount && s.frame % 60 == 1 && !attack_keys(false)) return false;
        if (Session.Options.UnitCount && s.frame == 606 && opponents == 1 && !attack_move_active()) return false;
        if (opponents > 5 || (opponents > 1 && !Session.Options.ShortGame)) {
            // On large maps, attack neighbouring bases before crossing the
            // map. In longer games, return for survivors after the buildings.
            int next = 0;
            for (int seat : {5, 3, 7, 1, 6, 2, 4}) {
                if (seat > opponents || PlayerPtr->Is_Ally(Houses[seat])) continue;
                if (base_at(seat).buildings) {
                    next = seat;
                    break;
                }
                if (!Session.Options.ShortGame && !next && game::has_forces(seat)) next = seat;
            }
            if (!next) return true;
            if (opponent != next) {
                opponent = (opponent + 1) % (opponents + 1);
                return push_key(SDL_SCANCODE_TAB);
            }
        } else if (opponents > 1 && PlayerPtr->Is_Ally(Houses[opponent])) {
            // The camera visits every seat, including friendly bases.
            if (opponent < opponents) {
                ++opponent;
                return push_key(SDL_SCANCODE_TAB);
            }
            return true;
        }
        if (Session.Options.ShortGame && opponents > 1 && opponent < opponents && !base_at(opponent).buildings) {
            ++opponent;
            return push_key(SDL_SCANCODE_TAB);
        }
        if (s.frame % 60 == 59) return push_key(SDL_SCANCODE_A);
        if (s.frame % 60 == 0) {
            if (!CurrentObject.Count()) return opponents > 1 || Session.Options.UnitCount;
            // Hold Ctrl+Shift through the tactical click. The engine must
            // let the advancing troops engage the starting guards en route.
            if (Session.Options.UnitCount && !attack_keys(true)) return false;
            return attack(opponent);
        }
        break;
    case 11:
        if (s.frame < 4) break;
        if (s.frame == 4 && (!owner.mobile || !enemy.mobile || owner.buildings || enemy.buildings)) return false;
        if (!select_vehicle(s.frame)) return false;
        if (s.frame == 19) {
            std::puts("ra2: click, multi-frame drag and single-frame drag OK");
            ++stage;
            return push_key(SDL_SCANCODE_F12);
        }
        break;
    }
    return true;
}

namespace {
bool on_screen(const Cell &cell)
{
    if (cell.X < 0 || cell.Y < 0 || cell.X >= MAP_CELL_W || cell.Y >= MAP_CELL_H ||
        !Map.In_Radar(cell) || !Map.Is_Valid(cell)) return false;
    Point2D p;
    if (!TacticalMap->Coord_To_Pixel(Map[cell].Center_Coord(), p)) return false;
    p += TacticalRect.Top_Left();
    return p.X >= TacticalRect.X && p.X < VisibleRect.Width - 176 && p.Y >= TacticalRect.Y &&
           p.Y < TacticalRect.Y + TacticalRect.Height && TacticalMap->Pixel_To_Cell(p) == cell;
}

} // namespace

bool click_open_site(const Base &owner)
{
    for (int radius = 2; radius <= 8; ++radius) {
        for (int i = -radius; i <= radius; ++i) {
            for (int j = -radius; j <= radius; ++j) {
                if (std::abs(i) != radius && std::abs(j) != radius) continue;
                const Cell cell(owner.x + i, owner.y + j);
                if (can_place(cell.X, cell.Y) && on_screen(cell))
                    return click(Map[cell].Center_Coord());
            }
        }
    }
    return false;
}
// Check the cells after Read_Scenario has resolved the generated TMP files.
// The route planner alone cannot verify what the units will encounter.
static bool crossing()
{
    struct Sample { int x, y; LandType land; bool pass, build; };
    constexpr Sample samples[] = {
        {55, 51, LAND_WATER, false, false}, {55, 54, LAND_ROAD, true, true},
        {66, 52, LAND_ROCK, false, false}, {68, 55, LAND_ROUGH, true, false}
    };
    for (auto s : samples) {
        const auto& cell = Map[Cell(s.x,s.y)];
        const auto& ground = Ground[s.land];
        if (cell.Land != s.land || ground.Build != s.build ||
            (ground.Cost[SPEED_WHEEL] > 0) != s.pass || (ground.Cost[SPEED_TRACK] > 0) != s.pass ||
            (ground.Cost[SPEED_FOOT] > 0) != s.pass) {
            std::fprintf(stderr,"ra2: %d,%d land %d, expected %d, build %d, wheel %.2f, track %.2f, foot %.2f\n",
                         s.x,s.y,int(cell.Land),int(s.land),ground.Build,ground.Cost[SPEED_WHEEL],
                         ground.Cost[SPEED_TRACK],ground.Cost[SPEED_FOOT]);
            return false;
        }
    }
    const auto& normal = Map[Cell(45,50)];
    const auto& rich = Map[Cell(75,74)];
    if (normal.Ramp != RAMP_WEST || rich.Ramp != RAMP_WEST ||
        normal.Tiberium_Type_Here() != 0 || normal.OverlayData != 7 ||
        rich.Tiberium_Type_Here() != 1 || rich.OverlayData != 9) {
        std::fputs("ra2: missing resources on slopes\n",stderr);
        return false;
    }
    std::puts("ra2: river and road verified after loading");
    return true;
}

static bool bridge_crossing(const char* axis)
{
    const bool vertical = *axis == 'y';
    const auto at = [vertical](int x, int y) { return vertical ? Cell(y,x) : Cell(x,y); };
    for (int x = 54; x <= 61; ++x) {
        for (int lane = 0; lane < 3; ++lane) {
            const auto& c = Map[at(x,56+lane)];
            const int kind = x == 54 ? (vertical ? 96 : 92) :
                             x == 61 ? (vertical ? 98 : 94) : (vertical ? 83 : 74) + x % 4;
            if (c.Land != LAND_ROAD || c.Overlay != kind || c.OverlayData != lane ||
                Ground[c.Land].Cost[SPEED_WHEEL] <= 0 || Ground[c.Land].Cost[SPEED_TRACK] <= 0) {
                std::fprintf(stderr,"ra2: span %d lane %d, expected %d, got %d data %d on land %d\n",
                             x,lane,kind,int(c.Overlay),int(c.OverlayData),int(c.Land));
                return false;
            }
        }
    }
    if (Map[at(57,55)].Land != LAND_WATER || Map[at(57,59)].Land != LAND_WATER) return false;
    // The original bridge code must also recompute vehicle routes after
    // each change. Check all three lanes before letting the AI play.
    const auto middle = at(57,57);
    const auto connected = [at] { return Map.Is_Same_Cell_Zone(at(52,57),at(63,57)); };
    if (!connected()) {
        std::puts("ra2: banks disconnected when bridge loaded");
        return false;
    }
    Map.Damage_Low_Bridge(middle);
    if (!Map.Damage_Low_Bridge(middle) || connected()) {
        std::puts("ra2: banks still connected when bridge destroyed");
        return false;
    }
    for (int lane = 56; lane <= 58; ++lane)
        if (Map[at(57,lane)].Land != LAND_WATER) return false;
    // The first low bridge set is handled by Repair_Train_Bridge.
    Map.Repair_Train_Bridge(middle);
    if (!connected()) {
        std::puts("ra2: banks disconnected after bridge repair");
        return false;
    }
    for (int lane = 56; lane <= 58; ++lane)
        if (Map[at(57,lane)].Land != LAND_ROAD) return false;
    std::puts("ra2: low bridge and water verified after loading, destruction and repair");
    return true;
}

static bool high_bridge(const char *sample)
{
    if (!sample[0]) return false;
    const bool vertical = sample[0] == 'y';
    const bool water = sample[1] == 'w';
    const bool gap = !std::strcmp(sample + 1, "under-gap");
    const auto at = [vertical](int i, int j) { return vertical ? Cell(j, i) : Cell(i, j); };
    const auto mid = at(57, 57);
    const auto links = [at] { return Map.Is_Same_Cell_Zone(at(52, 57), at(63, 57)); };
    const auto valley = [at] { return Map.Is_Same_Cell_Zone(at(57, 48), at(57, 67)); };
    for (int i = 54; i <= 61; ++i) {
        const auto& deck = Map[at(i, 57)];
        if (gap && i == 57) {
            if (deck.IsUnderBridge || deck.IsBridgeDeck) return false;
            continue;
        }
        int frame = vertical ? 9 : 0;
        if (gap && i == 56) frame = vertical ? 16 : 8;
        if (gap && i == 58) frame = vertical ? 17 : 7;
        if (!deck.IsBridgeDeck || deck.Overlay != (vertical ? OVERLAY_BRIDGE2 : OVERLAY_BRIDGE1) ||
            deck.OverlayData != frame || deck.IsBridgeEastWest == vertical) return false;
        for (int lane = 56; lane <= 58; ++lane) {
            const auto& c = Map[at(i, lane)];
            if (!c.IsUnderBridge || !c.IsBridgeTraversable || c.Height ||
                c.Land != (water ? LAND_WATER : LAND_CLEAR) ||
                (!gap && !Map.Is_Same_Cell_Zone(at(52, 57), c.CellID, MZONE_NORMAL, false, true)) ||
                Map.Is_Same_Cell_Zone(at(52, 57), c.CellID)) return false;
        }
    }
    if (!gap && (!links() || !valley() || Map.Damage_Bridge(mid) || !Map.Damage_Bridge(mid))) return false;
    if (links() || !valley() || Map[mid].IsUnderBridge) return false;
    Map.Repair_Bridge(mid);
    if (!links() || !valley() || !Map[mid].IsBridgeDeck) return false;
    std::puts("ra2: high bridge and valley verified after loading, destruction and repair");
    return true;
}

// A pier shares two spans. Damage from either verge must lower all
// three lanes together, and a repair from either shore must restore them.
static bool pier_damage(int pos, bool vertical, bool wood, Cell hut)
{
    const auto at = [vertical](int x, int y) { return vertical ? Cell(y,x) : Cell(x,y); };
    const auto centre = at(pos,57);
    const auto original = Map[centre].ITType;
    const int deck = (wood ? OVERLAY_BRIDGEHEAD21 : OVERLAY_BRIDGE1) + int(vertical);
    auto verify = [&](bool open) {
        for (int lane = -1; lane <= 1; ++lane) {
            const auto& c = Map[at(pos,57 + lane)];
            if (c.Height != (open ? BRIDGE_CELL_HEIGHT : 0) ||
                c.ITType != original + (open ? 0 : 4) ||
                c.SubTile != (vertical ? 2 + lane : 4 + 2 * lane)) return false;
        }
        for (int x : {pos - 1, pos + 1}) {
            const auto& c = Map[at(x,57)];
            if (c.Height || c.Land != LAND_WATER || !c.IsBridgeDeck || c.Overlay != deck) return false;
        }
        return Map.Is_Same_Cell_Zone(at(52,57),centre) == open &&
               Map.Is_Same_Cell_Zone(centre,at(63,57)) == open &&
               Map.Is_Same_Cell_Zone(at(52,57),at(63,57)) == open &&
               Map.Can_Repair_Bridge(hut) != open;
    };
    if (!verify(true)) return false;
    // A missing centre used to make the damage search follow unrelated
    // cells indefinitely. Reject the hit without changing the good lanes.
    auto& centre_tile = Map[centre];
    const auto index = centre_tile.SubTile;
    centre_tile.SubTile = 0;
    const bool changed = Map.Damage_Bridge(at(pos,56));
    centre_tile.SubTile = index;
    if (changed || !verify(true)) return false;
    for (int side : {-1, 1}) {
        const auto hit = at(pos,57 + side);
        if (Map.Damage_Bridge(hit) || !Map.Damage_Bridge(hit) || !verify(false)) return false;
        const auto shore = side < 0 ? hut : at(63,57);
        if (wood) Map.Repair_Train_Bridge(shore);
        else Map.Repair_Bridge(shore);
        if (!verify(true)) return false;
    }
    return true;
}

// Use the actual mouse and keyboard. Check both the path the scout
// takes and the repair action the engineer sees across a saved gap.
static bool bridge_hut_exercise(const char* axis, int& stage, int& marker, bool paused, int saved)
{
    using events::push_key;
    const bool wood = axis[0] == 'w';
    const bool high = wood || axis[0] == 'h';
    const bool vertical = std::strchr(axis, 'y') != nullptr;
    const auto at = [vertical](int x, int y) { return vertical ? Cell(y,x) : Cell(x,y); };
    const auto hut_at = high ? at(51,wood ? 53 : 54) : at(52,55);
    const auto middle = at(57,57);
    auto* hut = Map[hut_at].Cell_Building();
    const int deck = (wood ? OVERLAY_BRIDGEHEAD21 : OVERLAY_BRIDGE1) + int(vertical);
    auto intact = [&] { return !high || (Map[middle].IsBridgeDeck && Map[middle].Overlay == deck); };
    auto connected = [&] { return Map.Is_Same_Cell_Zone(at(52,57), at(63,57)); };
    UnitClass* scout = nullptr;
    for (int i = 0; i < Units.Count(); ++i) {
        auto* u = Units[i];
        if (u->House == PlayerPtr && !u->IsInLimbo && !std::strcmp(u->Class->Name(),"Probe")) scout = u;
    }
    InfantryClass* fixer = nullptr;
    for (int i = 0; i < Infantry.Count(); ++i) {
        auto* u = Infantry[i];
        if (u->House == PlayerPtr && !u->IsInLimbo && u->Class->IsEngineer) fixer = u;
    }
    const auto s = state();
    if (!hut || s.frame > 1250) return false;
    switch (stage) {
    case 0: if (s.frame == 4) {
        ++stage;
        if (high && std::strlen(axis) > 5 && !pier_damage(std::atoi(axis + 5),vertical,wood,hut_at))
            return false;
        if (!high) {
            // Neither high-bridge set exists in this theater. A shell
            // hitting grass must not start a pier search.
            const auto land = at(50,54);
            const auto old = Map[land].ITType;
            if (Map.Damage_Bridge(land) || Map[land].ITType != old) return false;
        }
        const bool river = !std::strcmp(axis, "river");
        return scout && Buildings.Count() == (river ? 6 : 1) && hut->Class->IsBridgeRepairHut &&
               intact() && connected() && !Map.Can_Repair_Bridge(hut_at) && push_key(SDL_SCANCODE_D);
    } break;
    case 1: if (s.frame == 46) { ++stage; return base().deployed && push_key(SDL_SCANCODE_1); } break;
    case 2: if (s.ready == Item::barracks) { ++stage; return click_open_site(base()); } break;
    case 3: if (s.offers[int(Item::engineer)].phase == Phase::available) {
        ++stage;
        return push_key(SDL_SCANCODE_8);
    } break;
    case 4: if (fixer && fixer->CanBeSelectedNow() && fixer->Get_Mission() == MISSION_GUARD) {
        marker = s.frame;
        ++stage;
        return fixer->What_Action(hut) == ACTION_NO_GREPAIR && scout && click(scout->PositionCoord);
    } break;
    case 5: if (s.frame >= marker + 4) {
        ++stage;
        return scout && scout->IsSelected && bridge_order_hint() &&
               events::push_key_state(SDL_SCANCODE_LCTRL,true,SDL_KMOD_CTRL);
    } break;
    case 6: if (s.frame >= marker + 8) {
        ++stage;
        Coord target = Map[middle].Center_Coord();
        if (high) target.Z += BRIDGE_LEPTON_HEIGHT;
        return click(target);
    } break;
    case 7: if (s.frame >= marker + 12) { ++stage; return events::push_key_state(SDL_SCANCODE_LCTRL,false); } break;
    case 8: if (!connected()) {
        ++stage;
        return fixer && fixer->What_Action(hut) == ACTION_GREPAIR && Map.Can_Repair_Bridge(hut_at) &&
               push_key(SDL_SCANCODE_F5);
    } break;
    case 9: if (saved > 0 && s.frame >= saved + 8) { stage = 11; return push_key(SDL_SCANCODE_F9); } break;
    case 11: {
        ++stage;
        return paused && saved == s.frame && !connected() && Map.Can_Repair_Bridge(hut_at) &&
               fixer && fixer->What_Action(hut) == ACTION_GREPAIR && push_key(SDL_SCANCODE_SPACE);
    }
    case 12: if (s.frame == saved + 4) { ++stage; return fixer && click(fixer->PositionCoord); } break;
    case 13: if (s.frame == saved + 8) {
        ++stage;
        return fixer && fixer->IsSelected && bridge_order_hint() && click(hut->Center_Coord());
    } break;
    case 14: if (!fixer && connected() && intact() && !Map.Can_Repair_Bridge(hut_at)) {
        ++stage;
        marker = s.frame;
        return scout && click(scout->PositionCoord);
    } break;
    case 15: if (s.frame >= marker + 4) {
        if (!scout || !scout->IsSelected) return false;
        ++stage;
        TacticalMap->Set_Tactical_Position(Map[at(63,57)].Center_Coord());
    } break;
    case 16: if (s.frame >= marker + 8) {
        ++stage;
        return click(Map[at(63,57)].Center_Coord());
    } break;
    case 17: if (scout && scout->Get_Cell() == at(63,57)) {
        std::puts("ra2: scout disabled bridge, saved gap, engineer repaired it and scout crossed OK");
        stage = 10;
        return push_key(SDL_SCANCODE_F12);
    } break;
    }
    return true;
}

// Drive actual player orders through a garrison, then walk into the
// space where the tree stood. Keep the same units across both reloads.
static bool civilian_exercise(int& stage, int& marker, bool paused, int saved)
{
    using events::push_key;
    const auto s = state();
    const auto owner = base();
    const Cell site(47, 45);
    auto* house = Map[Cell(50, 46)].Cell_Building();
    auto* tree = Map[site].Cell_Terrain();
    auto* walker = Infantry.Count() ? Infantry[0] : nullptr;
    auto ctrl = [](bool down) {
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.scancode = SDL_SCANCODE_LCTRL;
        e.key.mod = down ? SDL_KMOD_CTRL : 0;
        e.key.down = down;
        return SDL_PushEvent(&e);
    };
    auto clear = [](Cell p) {
        return Map[p].Is_Clear_To_Move(SPEED_TRACK, false, false) &&
               Map[p].Is_Clear_To_Build(SPEED_TRACK, BuildingTypes[1], PlayerPtr);
    };
    auto evacuated = [&] {
        return !house->GetOccupantCount() && house->House == Houses[2] &&
               walker && !walker->IsInLimbo && walker->CanBeSelectedNow();
    };
    if (s.frame > 1350 || !house) return false;
    switch (stage) {
    case 0: if (s.frame == 4) {
        ++stage;
        auto* second = Map[Cell(52, 51)].Cell_Building();
        return Terrains.Count() == 3 && Buildings.Count() == 2 && tree && tree->Strength == 32 &&
               house->House == Houses[2] && house->Strength == 320 && second && second->Strength == 240 &&
               !Map[site].Is_Clear_To_Move(SPEED_TRACK, false, false) &&
               !Map[site].Is_Clear_To_Build(SPEED_TRACK, BuildingTypes[1], PlayerPtr) &&
               !clear(Cell(50, 46)) && push_key(SDL_SCANCODE_D);
    } break;
    case 1: if (s.frame == 45) { ++stage; return owner.deployed && push_key(SDL_SCANCODE_1); } break;
    case 2: if (s.ready == Item::barracks) { ++stage; return click_open_site(owner); } break;
    case 3: if (s.offers[int(Item::infantry)].phase == Phase::available) {
        ++stage;
        return push_key(SDL_SCANCODE_3);
    } break;
    case 4: if (s.frame >= 190 && walker && walker->CanBeSelectedNow() && walker->Get_Mission() == MISSION_GUARD) {
        ++stage;
        marker = s.frame;
        return walker->House == PlayerPtr && house->CanBeOccupiedBy(walker) && push_key(SDL_SCANCODE_A);
    } break;
    case 5: if (s.frame == marker + 3) {
        ++stage;
        return walker && walker->IsSelected && click(house->Center_Coord());
    } break;
    case 6: if (house->GetOccupantCount() == 1 && house->House == PlayerPtr) {
        ++stage;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 7:
        // Evacuate by hotkey, then reload the occupied house for the mouse test.
        if (saved <= 0) break;
        if (s.frame == saved + 4) return house->IsSelected || click(house->Center_Coord());
        if (s.frame == saved + 8)
            return CurrentObject.Count() == 1 && CurrentObject[0] == house &&
                   house->House == PlayerPtr && house->GetOccupantCount() == 1 && house->Occupants[0] == walker &&
                   events::push_group(SDL_SCANCODE_D, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL);
        if (s.frame >= saved + 12 && evacuated()) {
            ++stage;
            return !window::game_key_held('D') && push_key(SDL_SCANCODE_F9);
        }
        break;
    case 8: {
        // Skip 10, the completion state of BaseFieldExercise.
        stage = 11;
        auto* pine = Map[Cell(44, 48)].Cell_Terrain();
        return paused && s.frame == saved && tree && tree->Get_Image_Data() && pine && pine->Get_Image_Data() &&
               house->House == PlayerPtr && house->GetOccupantCount() == 1 && house->CanOccupyFire() &&
               house->Occupants[0] == walker && push_key(SDL_SCANCODE_SPACE);
    }
    case 11: if (s.frame == saved + 4) { ++stage; return click(house->Center_Coord()); } break;
    case 12: if (s.frame == saved + 8) { ++stage; return house->IsSelected && ctrl(true); } break;
    case 13: if (s.frame == saved + 12) { ++stage; return tree && click(tree->Center_Coord()); } break;
    case 14: if (s.frame == saved + 16) { ++stage; return ctrl(false); } break;
    case 15: if (tree && tree->Strength == 16) { ++stage; return house->Get_Mission() == MISSION_ATTACK; } break;
    case 16: if (!tree && Terrains.Count() == 2) {
        ++stage;
        return clear(site) && house->IsSelected && click(house->Center_Coord());
    } break;
    case 17: if (evacuated()) {
        ++stage;
        marker = s.frame;
        return push_key(SDL_SCANCODE_A);
    } break;
    case 18: if (s.frame >= marker + 5) {
        ++stage;
        return walker && walker->IsSelected && click(Map[site].Center_Coord());
    } break;
    case 19: if (walker && walker->Get_Cell() == site) {
        ++stage;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 20: if (saved > marker && s.frame == saved + 12) {
        ++stage;
        return push_key(SDL_SCANCODE_F9);
    } break;
    case 21:
        if (!paused || s.frame != saved || tree || Terrains.Count() != 2 ||
            !walker || walker->Get_Cell() != site || house->House != Houses[2]) return false;
        std::puts("ra2: garrison, fire, exit, cleared tree and two restores OK");
        stage = 10;
        return push_key(SDL_SCANCODE_F12);
    }
    return true;
}

bool BaseFieldExercise::input(bool paused, int saved, const char *outcome)
{
    using events::push_key;
    const auto s = state();
    if (auto* axis = std::getenv("RA2_TEST_HUT")) return bridge_hut_exercise(axis,stage,built,paused,saved);
    if (std::getenv("RA2_TEST_NEUTRAL")) return civilian_exercise(stage, built, paused, saved);
    const auto* high = std::getenv("RA2_TEST_HIGH_BRIDGE");
    const auto owner = base(), enemy = base(true);
    if (s.frame > 6000 || (outcome && stage != 8)) return false;
    const bool landing = naval() && landing_battle();
    if (stage == 8 && landing) {
        attack = landing_parties.attack(1);
        if (const auto* site = harbor()) {
            // Build at the exact site shown by F4. A valid preview must
            // also pass the engine's proximity and foundation checks.
            if (s.ready == Item::shipyard) return place(site->dock_x, site->dock_y, Item::shipyard);
            if (!ordered_ferry && s.offers[int(Item::shipyard)].deployed &&
                s.offers[int(Item::ferry)].phase == Phase::available) {
                ordered_ferry = true;
                return order(Item::ferry);
            }
            if (attack) {
                if (!ordered_ferry || !s.offers[int(Item::ferry)].deployed) return false;
                std::puts("ra2: local shipyard and ferry ready at the F4 site");
            }
        }
    }
    if (stage > 2 && stage <= 8) {
        mining |= s.ore < initial_ore;
        // Depending on the route and the AI build order, infantry can
        // reach the target before any vehicle. Count a real attack order
        // from a hostile seat, not the presence of a particular unit type.
        if (!landing && !attack) {
            auto attacking = [](auto& group) {
                for (int i = 0; i < group.Count(); ++i) {
                    auto *u = group[i];
                    if (u->IsInLimbo || u->Strength <= 0 || !u->House || u->House == PlayerPtr ||
                        u->House->HeapID >= Session.MaxPlayers || PlayerPtr->Is_Ally(u->House)) continue;
                    if (u->Get_Mission() == MISSION_ATTACK && u->TarCom) return true;
                }
                return false;
            };
            attack = attacking(Units) || attacking(Infantry) || attacking(Aircraft);
        }
        for (int i = 0; high && stage == 8 && !crossed && i < Units.Count(); ++i) {
            auto *unit = Units[i];
            if (unit->House == Houses[1] && !unit->IsInLimbo) {
                // The AI starts beyond the far bank or upriver. Track one
                // vehicle through the middle and out the opposite side.
                const bool below = high[1] == 'u';
                const auto p = unit->Get_Cell();
                const int along = (high[0] == 'x') != below ? p.X : p.Y;
                if (crossing_id < 0 && along >= 56 && along <= 58 && Map[p].IsUnderBridge) {
                    if (unit->IsOnBridge == below ||
                        unit->PositionCoord.Z != (below ? 0 : BRIDGE_LEPTON_HEIGHT)) return false;
                    crossing_id = unit->ID;
                }
                if (crossing_id >= 0 && crossing_id == unit->ID && along <= 53 && !Map[p].IsUnderBridge) {
                    crossed = true;
                    std::printf("ra2: vehicle crossed %s the bridge\n", below ? "under" : "over");
                }
            }
        }
    }
    switch (stage) {
    case 0: if (s.frame == 4) {
        if (std::getenv("RA2_TEST_RIVER") && !crossing()) return false;
        ++stage;
        if (const auto* axis = std::getenv("RA2_TEST_BRIDGE"))
            if (!bridge_crossing(axis)) return false;
        if (high && !high_bridge(high)) return false;
        if (Terrains.Count() || Buildings.Count())
            std::printf("ra2: loaded trees %d structures %d\n", Terrains.Count(), Buildings.Count());
        initial_ore = s.ore;
        std::printf("ra2: base field ore %d at frame %d\n", initial_ore, s.frame);
        return initial_ore > 0 && owner.mobile && enemy.mobile && push_key(SDL_SCANCODE_D);
    } break;
    case 1: if (s.frame == 45) {
        ++stage;
        return owner.deployed && enemy.deployed && push_key(SDL_SCANCODE_5);
    } break;
    case 2: if (s.ready == Item::refinery) {
        ++stage;
        built = s.frame;
        return click_open_site(owner);
    } break;
    case 3: if (s.frame == built + 45) {
        ++stage;
        return owner.buildings == 2 && s.offers[int(Item::harvester)].deployed && push_key(SDL_SCANCODE_F5);
    } break;
    case 4: if (s.frame == saved + 35) { ++stage; return push_key(SDL_SCANCODE_F9); } break;
    case 5: ++stage; return paused && saved == s.frame && owner.buildings == 2 && push_key(SDL_SCANCODE_SPACE);
    case 6: if (s.frame >= saved + 10) { ++stage; return push_key(SDL_SCANCODE_TAB); } break;
    case 7: if (s.frame >= saved + 14) {
        ++stage;
        const auto target = base_at(1);
        if (landing && harbor() && !order(Item::shipyard)) return false;
        return target.deployed && on_screen(Cell(target.x, target.y)) && push_key(SDL_SCANCODE_HOME);
    } break;
    case 8: if (outcome || (attack && mining && enemy.troops >= (landing ? 1 : 2) && enemy.buildings >= 5 && (!high || crossed))) {
        ++stage;
        return attack && mining && enemy.buildings >= 5 && (!high || crossed) && push_key(SDL_SCANCODE_R);
    } break;
    case 9: if (s.frame == 4) { ++stage; return owner.mobile && enemy.mobile && push_key(SDL_SCANCODE_F12); } break;
    }
    return true;
}
} // namespace ra2::factory
