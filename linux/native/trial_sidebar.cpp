// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_sidebar.h"
#include "lan_chat.h"
#include "factory_panel.h"
#include "base_mission_test.h"
#include "trial_engineer.h"
#include "trial_shields.h"
#include "production_mission_test.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_surface.h"
#include "_tactica.h"
#include "dsurface.h"
#include "cell.h"
#include "building.h"
#include "infantry.h"
#include "sidebar.h"
#include "_tooltip.h"
#include "cctooltip.h"
#include "goptions.h"
#include "tactical.h"
#include <cstdio>
#include <cstring>

namespace ra2::factory {
namespace {
const auto& cameo_button(const SidebarClass::StripClass& strip, int slot)
{
    using Strip = SidebarClass::StripClass;
    return Strip::SelectButton[strip.ID * Strip::BUTTONS_PER_STRIP + slot];
}

bool press(const GadgetClass& button)
{
    return events::push_click(SDL_Point{button.X + button.Width / 2, button.Y + button.Height / 2});
}

bool select_icon(RTTIType type, int id)
{
    auto& strip = Map.Column[Map.ActiveTabIndex];
    for (int i = 0; i < strip.BuildableCount; ++i) {
        const auto& item = strip.Buildables[i];
        if (item.BuildableType != type || item.BuildableID != id) continue;
        const int slot = i - strip.TopIndex * SidebarClass::COLUMNS;
        if (slot < 0 || slot >= Map.GetVisibleCameoCount()) return false;
        return press(cameo_button(strip, slot));
    }
    return false;
}

bool click_world(const Coord& coord)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(coord, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y});
}

bool hover_at(SDL_Point point)
{
    SDL_Event event{};
    event.type = SDL_EVENT_MOUSE_MOTION;
    if (auto* window = SDL_GetKeyboardFocus()) event.motion.windowID = SDL_GetWindowID(window);
    return window::to_window(point.x + .5f, point.y + .5f, &event.motion.x, &event.motion.y) && SDL_PushEvent(&event);
}

bool place_at(Cell site, bool hover = false)
{
    // The engine centers the building footprint around the mouse.
    site -= Map.ZoneOffset;
    Point2D p;
    if (!TacticalMap->Coord_To_Pixel(site.As_Coord(), p)) return false;
    SDL_Point point{p.X + TacticalRect.X, p.Y + TacticalRect.Y};
    return hover ? hover_at(point) : events::push_click(point);
}
}

// Base battles have no briefing dialog to switch tips on. Hover an actual
// cameo both on the first map and after the quick-load reinstalls it.
bool test_radar_tips(const char* left, const char* right)
{
    auto matches = [](int id, const char* key) {
        ToolTip t;
        return ToolTips && ToolTips->Find(id, &t) && t.Region.Width > 0 && t.Region.Height > 0 &&
               t.Text && !std::strcmp(reinterpret_cast<const char*>(t.Text), key);
    };
    return matches(242, left) && matches(243, right);
}

bool test_icon_tip(int elapsed)
{
    if (!ToolTips || !Options.ToolTips || Map.ActiveTabIndex < 0 || Map.ActiveTabIndex >= 4) return false;
    if (elapsed == 0) {
        if (!test_radar_tips("Tip:HomeBase", "Tip:OptionsButton")) return false;
        const auto& strip = Map.Column[Map.ActiveTabIndex];
        if (!strip.BuildableCount) return false;
        const auto& b = cameo_button(strip, 0);
        ToolTips->Save_Timer_Delay();
        ToolTips->Set_Timer_Delay(0);
        return hover_at({b.X + 5, b.Y + 5});
    }
    if (elapsed == 2) {
        ToolTips->Restore_Timer_Delay();
        if (!ToolTips->IsToolTipShowing()) return false;
        ToolTips->Activate(false);
        return !ToolTips->IsToolTipShowing();
    }
    return true;
}

// Mouse orders are still sent by the engine. Remember the icon so P and C
// act on the same queue as the player's most recent click.
void Panel::track_icon()
{
    if (!Map.IsSidebarActive || Map.ActiveTabIndex < 0 || Map.ActiveTabIndex >= 4) return;
    auto& strip = Map.Column[Map.ActiveTabIndex];
    for (int slot = 0; slot < Map.GetVisibleCameoCount(); ++slot) {
        int index = strip.TopIndex * SidebarClass::COLUMNS + slot;
        if (index >= strip.BuildableCount) break;
        const auto& b = cameo_button(strip, slot);
        if (mouse_x < b.X || mouse_x >= b.X + b.Width || mouse_y < b.Y || mouse_y >= b.Y + b.Height) continue;
        const auto& icon = strip.Buildables[index];
        auto item = product_for(icon.BuildableType, icon.BuildableID);
        if (item != Item::none) selected = item;
        return;
    }
}

// Keep the tab change and the order on separate frames.
bool select_icon_order(Item item, int& stage)
{
    const int tab = item == Item::watch ? 1 : item == Item::shipyard || item == Item::pad || item == Item::power ? 0 : 3;
    if (Map.ActiveTabIndex != tab) return press(Map.TabButtons[tab]);
    auto& strip = Map.Column[tab];
    for (int i = 0; i < strip.BuildableCount; ++i) {
        const auto& icon = strip.Buildables[i];
        if (product_for(icon.BuildableType, icon.BuildableID) == item) {
            ++stage;
            return select_icon(icon.BuildableType, icon.BuildableID);
        }
    }
    return false;
}

// Keep the native buttons, animations and construction cursor. The trial
// supplies status and shortcut labels around the engine's gadget area.
bool Panel::draw_engine(pixels::Canvas c, bool paused, const char* note, bool custom, int chapter, int total)
{
    using namespace pixels;
    if (!SidebarSurface || SidebarSurface->Bytes_Per_Pixel() != sizeof(Color) ||
        SidebarSurface->Get_Height() != c.height || SidebarSurface->Get_Width() > c.width) return false;
    auto* source = static_cast<const unsigned char*>(SidebarSurface->Lock());
    if (!source) return false;
    const int w = SidebarSurface->Get_Width();
    for (int y = 0; y < c.height; ++y)
        std::memcpy(c.pixels + y * c.pitch, source + y * SidebarSurface->Stride(), w * sizeof(Color));
    SidebarSurface->Unlock();
    c.box(w, 0, c.width - w, c.height, dark);
    c.box(0, 0, c.width, 16, dark);
    c.label(10, 3, "CREDITS", muted, 1);
    const bool online = game == Game::host || game == Game::guest;
    current = state(shortcut_site);
    const auto& s = current;
    if (Map.PendingObject) shortcut_site = Item::none;
    const bool placing = shortcut_site != Item::none && s.ready == shortcut_site;
    if (placing) preview();
    else count = 0;
    center_dock = Map.PendingObject != nullptr;
    window::set_guide(outline, this);
    char cash[24];
    std::snprintf(cash, sizeof(cash), "%d", s.credits);
    c.label(152 - int(std::strlen(cash)) * 6, 3, cash, amber, 1);
    c.box(0, 46, c.width, 110, dark);
    const auto cover = shield();
    c.label(10, 50, chapter ? "CAMPAIGN" : custom ? "Custom mission" : battle ? flight() ? "AIR SUPPORT" : "BASE BATTLE" :
            naval() ? "Naval trial" : flight() ? "Flight trial" : engineers() ? "ENGINEER" : "PRODUCTION", paper, 1);
    if (chapter) {
        std::snprintf(cash,sizeof(cash),"%d/%d",chapter,total);
        // Reserve x >= 104 for the minimap toggle, even when it is closed.
        c.label(67,50,cash,cyan,1);
    }
    c.label(12, 85, "POWER USED / MAX", muted, 1);
    std::snprintf(cash, sizeof(cash), "%d/%d", s.drain, s.supply);
    c.label(152 - int(std::strlen(cash)) * 6, 85, cash, cyan, 1);
    const bool mobile = battle && base().mobile;
    c.label(12, 106, mobile ? (harbor() ? "D DEPLOY / F4 COAST" : "D DEPLOY BASE") :
            harbor() ? "F4 COAST" : "SPACE PAUSE / PLAY", paper, 1);
    c.label(12, 122, online ? ra2::game::LanChat::beacon_hint() : battle ? "A SELECT ARMY" : "F5/F9 QUICK SAVE/LOAD", paper, 1);
    c.label(12, 138, online ? ra2::game::LanChat::hint() : "F6/F10 DISK SAVE/LOAD", muted, 1);
    auto label = [&](const GadgetClass& button, const char* text) {
        c.label(button.X - SidebarRect.X + 5, button.Y + 8, text, paper, 1);
    };
    label(Map.Repair, "Repair");
    label(Map.Power, "Sell");
    label(Map.Upgrade, "DOWN");
    label(Map.Waypoint, "UP");
    const char* tabs[] = {"BLD", "DEF", "INF", "VEH"};
    for (int i = 0; i < 4; ++i) label(Map.TabButtons[i], tabs[i]);
    constexpr const char* titles[] = {
        "BARRACKS", "WORKSHOP", "INFANTRY", "VEHICLE", "REFINERY", "POWER",
        "MINER", "PAD", "KITE", "SHIPYARD", "PATROL", "FERRY", "ENGINEER", "SENTRY"
    };
    static_assert(sizeof(titles) / sizeof(*titles) == int(Item::none));
    auto& strip = Map.Column[Map.ActiveTabIndex];
    for (int slot = 0; slot < Map.GetVisibleCameoCount(); ++slot) {
        int index = strip.TopIndex * SidebarClass::COLUMNS + slot;
        if (index >= strip.BuildableCount) break;
        const auto& entry = strip.Buildables[index];
        const int id = entry.BuildableID;
        const auto& b = cameo_button(strip, slot);
        const char* name = nullptr;
        const auto item = product_for(entry.BuildableType, id);
        if (item != Item::none) name = titles[int(item)];
        else if (entry.BuildableType == RTTI_BUILDINGTYPE && !id) name = "YARD";
        else if (entry.BuildableType == RTTI_UNITTYPE) name = "VEHICLE";
        else if (entry.BuildableType == RTTI_SPECIAL) name = "Shield";
        if (name) c.label(b.X - SidebarRect.X + 4, b.Y + 37, name, paper, 1);
    }
    const auto* bridge = battle ? bridge_order_hint() : nullptr;
    c.box(0, c.height - 35, c.width, 35, dark);
    c.label(10, c.height - 31, note ? note : paused ? "PAUSED" : Map.PendingObject || placing ? "CLICK A TILE TO PLACE" :
            cover.targeting ? "TARGET A BUILDING" : cover.blackout > 0 ? "POWER OUTAGE" :
            s.ready != Item::none ? "CLICK READY ICON" : cover.ready ? "DEF OR F FOR SHIELD" :
            notice && SDL_GetTicks() < expires ? notice : mobile ? "D DEPLOY BASE" : bridge ? bridge :
            engineers() && !battle && !custom ? engineer_sites().hint(s) : "RIGHT CLICK TO HOLD", amber, 1);
    c.label(10, c.height - 15, online ? "F12 OR ESC TO LEAVE" : "R RESTART  F12 EXIT", muted, 1);
    return true;
}

// Exercise the original gadgets through the window event queue. No orders
// are submitted through the trial's production shortcuts.
bool SentryExercise::input(bool paused, int saved, bool engine, bool recording)
{
    using events::push_key;
    const auto s = state();
    const auto& watch = s.offers[int(Item::watch)];
    const auto& power = s.offers[int(Item::power)];
    const bool ready = watch.phase == Phase::ready && power.phase == Phase::ready;
    auto choose = [&](Item item) {
        if (engine) return select_icon_order(item, stage);
        ++stage;
        return click_panel_order(item);
    };
    auto place = [&](Cell cell) {
        if (engine && !Map.PendingObject) return true;
        ++stage;
        return engine ? place_at(cell) : click_world(Map[cell].Center_Coord());
    };
    if (Frame > 450) return false;
    switch (stage) {
    case 0: if (Frame == 4) {
        plants = power.deployed;
        supply = s.supply;
        drain = s.drain;
        return choose(Item::power);
    } break;
    case 1: if (power.phase == Phase::working) return choose(Item::watch); break;
    case 2: if (Frame >= 16 && watch.phase == Phase::working) {
        ++stage;
        return power.phase == Phase::working && push_key(SDL_SCANCODE_P);
    } break;
    case 3: if (watch.phase == Phase::paused) {
        ++stage;
        return power.phase == Phase::working && push_key(SDL_SCANCODE_P);
    } break;
    case 4: if (watch.phase == Phase::working) {
        ++stage;
        return push_key(SDL_SCANCODE_C);
    } break;
    case 5: if (watch.phase == Phase::available) {
        return power.phase == Phase::working && choose(Item::watch);
    } break;
    case 6: if (ready) {
        if (recording) { stage = 9; break; }
        frame = Frame;
        ++stage;
        return push_key(SDL_SCANCODE_F5);
    } break;
    case 7: if (Frame == frame + 4) {
        ++stage;
        return saved == frame && push_key(SDL_SCANCODE_F9);
    } break;
    case 8:
        ++stage;
        return paused && Frame == frame && ready && push_key(SDL_SCANCODE_SPACE);
    case 9:
        // Session::Resume locks the engine's controls for the first four frames.
        if (!recording && Frame < frame + 4) break;
        return ready && choose(Item::watch);
    case 10: return place(Cell(18, 21));
    case 11: if (watch.deployed == 1) {
        return power.phase == Phase::ready && choose(Item::power);
    } break;
    case 12: return place(Cell(13, 19));
    case 13: if (power.deployed == plants + 1 && s.supply == supply + 100 && s.drain == drain + 20) {
        ++stage;
        return watch.deployed == 1 && s.credits == 14640 && s.ready == Item::none && push_key(SDL_SCANCODE_F12);
    } break;
    }
    return true;
}

bool SidebarExercise::input(bool recording)
{
    const auto s = state();
    const auto& infantry = s.offers[int(Item::infantry)];
    const auto& car = s.offers[int(Item::vehicle)];
    const auto cover = shield();
    const auto done = [&] {
        stage = 21;
        return events::push_key(SDL_SCANCODE_F12);
    };
    if (Frame > 1150) return false;
    switch (stage) {
    case 0: if (Frame == 4) {
        ++stage;
        return test_radar_tips("Tip:BriefingButton", recording ? "Tip:PauseGame" : "Tip:OptionsButton") &&
               Map.IsSidebarActive && Map.ActiveTabIndex == 0 && select_icon(RTTI_BUILDINGTYPE, 1);
    } break;
    case 1: if (s.ready == Item::barracks) {
        ++stage;
        return select_icon(RTTI_BUILDINGTYPE, 1);
    } break;
    case 2: if (Map.PendingObject) {
        const Cell blocked(16, 18), clear(13, 19);
        if (!preview) {
            preview = Frame;
            return place_at(blocked, true);
        }
        if (Frame == preview + 4)
            return Map[blocked].IsCursorHere && place_at(clear, true);
        if (Frame < preview + 8) break;
        ++stage;
        return Map[clear].IsCursorHere && Map.ProximityCheck && place_at(clear);
    } break;
    case 3: if (infantry.phase == Phase::available) {
        if (engineers()) {
            // The enemy workshop occupies the regular construction site.
            // Capture it instead of placing another one on top of it.
            stage = 12;
            return press(Map.TabButtons[2]);
        }
        ++stage;
        return s.offers[int(Item::barracks)].deployed && select_icon(RTTI_BUILDINGTYPE, 2);
    } break;
    case 4: if (s.ready == Item::workshop) {
        ++stage;
        return select_icon(RTTI_BUILDINGTYPE, 2);
    } break;
    case 5: if (Map.PendingObject) {
        ++stage;
        return place_at(Cell(19, 17));
    } break;
    case 6: if (car.phase == Phase::available) {
        ++stage;
        return s.offers[int(Item::workshop)].deployed &&
               (Map.ActiveTabIndex == 2 || press(Map.TabButtons[2]));
    } break;
    case 7: if (Map.ActiveTabIndex == 2) {
        ++stage;
        return select_icon(RTTI_INFANTRYTYPE, 0);
    } break;
    case 8: if (infantry.phase == Phase::working) {
        ++stage;
        return press(Map.TabButtons[3]);
    } break;
    case 9: if (Map.ActiveTabIndex == 3) {
        ++stage;
        return select_icon(RTTI_UNITTYPE, 0);
    } break;
    case 10: if (car.phase == Phase::working) {
        ++stage;
        return infantry.count && press(Map.TabButtons[0]);
    } break;
    case 11: if (Map.ActiveTabIndex == 0 && car.deployed && infantry.deployed) {
        if (s.credits != (engineers() ? 14420 : 14300)) return false;
        if (!cover.enabled()) return done();
        if (cover.present) {
            stage = 17;
            return true;
        }
        stage = 15;
        return select_icon(RTTI_BUILDINGTYPE, 4);
    } break;
    case 12: if (Map.ActiveTabIndex == 2) {
        ++stage;
        return select_icon(RTTI_INFANTRYTYPE, 1);
    } break;
    case 13: if (s.offers[int(Item::engineer)].deployed) {
        ++stage;
        return Infantry.Count() == 1 && click_world(Infantry[0]->PositionCoord);
    } break;
    case 14: if (Infantry.Count() && Infantry[0]->IsSelected) {
        auto* workshop = Map[Cell(19, 17)].Cell_Building();
        stage = 6;
        return workshop && Infantry[0]->What_Action(workshop) == ACTION_CAPTURE &&
               click_world(workshop->Center_Coord());
    } break;
    case 15: if (s.ready == Item::power) {
        ++stage;
        return select_icon(RTTI_BUILDINGTYPE, 4);
    } break;
    case 16: if (Map.PendingObject) {
        ++stage;
        return place_at(Cell(15, 15));
    } break;
    case 17: if (cover.ready) {
        ++stage;
        return press(Map.TabButtons[1]);
    } break;
    case 18: if (Map.ActiveTabIndex == 1) {
        ++stage;
        return select_icon(RTTI_SPECIAL, cover.slot);
    } break;
    case 19: if (cover.targeting) {
        ++stage;
        auto* hub = Map[Cell(16, 18)].Cell_Building();
        return hub && click_world(hub->Center_Coord());
    } break;
    case 20: if (cover.blackout > 0) {
        auto* hub = Map[Cell(16, 18)].Cell_Building();
        return hub && hub->IsIronCurtained() && !cover.ready && done();
    } break;
    }
    return true;
}
}
