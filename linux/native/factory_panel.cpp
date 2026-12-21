// SPDX-License-Identifier: GPL-3.0-or-later
#include "factory_panel.h"
#include "trial_art.h"
#include "trial_shields.h"
#include "trial_engineer.h"
#include "base_mission_test.h"
#include "panel_shortcuts.h"
#include "input_events.h"
#include "lan_lobby.h"
#include "lan_chat.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "rules.h"
#include "cell.h"
#include "building.h"
#include "unit.h"
#include "_rect.h"
#include "_tactica.h"
#include "tactical.h"
#include "stimer.h"
#include <cstdio>
#include <cstdlib>

namespace ra2::factory {
namespace {
constexpr int top = 122, step_y = 46;
int panel_left() { return VisibleRect.Width - 168; }
int row_height()
{
    const int count = products();
    return count >= 10 ? 320 / count : count == 9 ? 36 : count == 8 ? 40 : step_y;
}
constexpr const char* names[] = {"BARRACKS", "WORKSHOP", "INFANTRY", "VEHICLE", "REFINERY", "POWER", "MINER",
                                  "LANDING PAD", "KITE", "SHIPYARD", "PATROL BOAT", "HOVERCRAFT", "ENGINEER", "SENTRY"};
static_assert(std::size(names) == int(Item::none));

// Scale the 60x48 image by whole blocks. Averaging keeps thin strokes
// visible even in the 14-row layout and leaves transparent areas intact.
int thumbnail(pixels::Canvas c, int y, int spacing, const unsigned short* image)
{
    constexpr int x = 21;
    const int shrink = spacing >= 31 ? 2 : spacing >= 23 ? 3 : 4;
    const int width = 60 / shrink, height = 48 / shrink;
    y += (spacing - 5 - height) / 2; // stop above the progress bar
    if (x + width > c.width || y + height > c.height) return 29;
    const int count = shrink * shrink;
    for (int row = 0; row < height; ++row) {
        auto* out = c.pixels + (y + row) * c.pitch + x;
        for (int col = 0; col < width; ++col) {
            int r = 0, g = 0, b = 0;
            for (int dy = 0; dy < shrink; ++dy) {
                const auto* src = image + (row * shrink + dy) * 60 + col * shrink;
                for (int dx = 0; dx < shrink; ++dx) {
                    const auto p = src[dx] ? src[dx] : out[col];
                    r += p >> 11;
                    g += (p >> 5) & 63;
                    b += p & 31;
                }
            }
            out[col] = pixels::Color((r / count << 11) | (g / count << 5) | (b / count));
        }
    }
    return x + width + 5;
}

const char* naval_hint(const State& s)
{
    if (s.at_island) return "CLICK AGAIN TO UNLOAD";
    if (s.aboard) return "MOVE TO THE ISLAND";
    const auto have = [&](Item item) { return s.offers[int(item)].deployed > 0; };
    if (!s.landed) {
        if (!have(Item::ferry)) return have(Item::shipyard) ? "0 BUILD HOVERCRAFT" : "8 BUILD SHIPYARD";
        if (have(Item::vehicle)) return "VEHICLE TO HOVERCRAFT";
        if (have(Item::infantry)) return "INFANTRY TO HOVERCRAFT";
        return have(Item::barracks) ? "3 TRAIN INFANTRY" : "1 BUILD BARRACKS";
    }
    if (!s.enemy_ships) return "HARBOR CLEAR / R RETRY";
    if (!have(Item::boat)) return have(Item::shipyard) ? "9 BUILD PATROL BOAT" : "8 BUILD SHIPYARD";
    return "SINK THE BLUE BOAT";
}

const char* phase(Item item, Phase state, const State& current)
{
    switch (state) {
    case Phase::available: return nullptr;
    case Phase::ready: return "READY";
    case Phase::working: return "IN PRODUCTION";
    case Phase::paused: return "ON HOLD";
    case Phase::queued: return "QUEUED";
    case Phase::funds: return "WAITING FOR CREDITS";
    case Phase::locked:
        if (item == Item::infantry || item == Item::engineer) return "NEEDS BARRACKS";
        if (item == Item::boat || item == Item::ferry) return "NEEDS SHIPYARD";
        if (item == Item::aircraft) return current.offers[int(Item::pad)].deployed ? "NO FREE PAD" : "NEEDS PAD";
        if (item == Item::vehicle || item == Item::harvester) return "NEEDS WORKSHOP";
        return "YARD BUSY";
    }
    return nullptr;
}

bool position(const Cell& cell, SDL_Point& pixel)
{
    Point2D p;
    if (cell.X < 0 || cell.Y < 0 || cell.X >= MAP_CELL_W || cell.Y >= MAP_CELL_H ||
        !Map.In_Radar(cell) || !Map.Is_Valid(cell) ||
        !TacticalMap->Coord_To_Pixel(Map[cell].Center_Coord(), p)) return false;
    pixel = {p.X + TacticalRect.X, p.Y + TacticalRect.Y};
    return true;
}
}

bool click_panel_order(Item item)
{
    for (int i = 0; i < products(); ++i) {
        if (item_at(i) == item)
            return events::push_click(SDL_Point{panel_left() + 75, top + i * row_height() + 9});
    }
    return false;
}

const Harbor* harbor()
{
    static const auto site = [] {
        Harbor p{};
        const char* text = std::getenv("RA2_TRIAL_HARBOR");
        char extra;
        if (!text || std::sscanf(text, "%3d,%3d,%3d,%3d,%3d,%3d%c", &p.base_x, &p.base_y,
                                 &p.dock_x, &p.dock_y, &p.sea_x, &p.sea_y, &extra) != 6)
            return Harbor{};
        for (int n : {p.base_x, p.base_y, p.dock_x, p.dock_y, p.sea_x, p.sea_y})
            if (n <= 0 || n >= MAP_CELL_W - 2 || n >= MAP_CELL_H - 2) return Harbor{};
        return p;
    }();
    return site.base_x ? &site : nullptr;
}

bool Panel::focus_harbor()
{
    if (!find_coast) return false;
    find_coast = false;
    const auto* h = harbor();
    if (!h || Rule->Shroud) return false;
    const Cell middle((h->base_x + h->dock_x + 1) / 2, (h->base_y + h->dock_y + 1) / 2);
    if (!Map.Is_Valid(middle) || !Map.In_Radar(middle)) return false;
    TacticalMap->Set_Tactical_Position(Map[middle].Center_Coord());
    coast_until = SDL_GetTicks() + 12000;
    notify("GOLD BASE / BLUE DOCK");
    return true;
}

void Panel::hide()
{
    // The player can rebind the engine's ToggleRepair and ToggleSell
    // commands while the panel is hidden by the options dialog.
    repair_key.clear();
    sell_key.clear();
    count = 0;
    coast_until = 0;
    find_coast = false;
    window::set_guide(nullptr);
}

void Panel::reset()
{
    hide();
    current = {};
    selected = Item::barracks;
    shortcut_site = Item::none;
    notice = nullptr;
}

void Panel::notify(const char* text)
{
    notice = text;
    expires = SDL_GetTicks() + 1700;
}

bool Panel::service_mode() const
{
    return Map.IsRepairMode || Map.IsSellMode || Map.IsTargettingMode != SUPER_NONE;
}

void Panel::leave_service()
{
    Map.IsTargettingMode = SUPER_NONE;
    if (Map.IsRepairMode) Map.Repair_Mode_Control(0);
    if (Map.IsSellMode) Map.Sell_Mode_Control(0);
}

void Panel::command(Item item, bool right)
{
    selected = item;
    const auto& offer = current.offers[int(item)];
    if (right) {
        if (offer.phase == Phase::working || offer.phase == Phase::funds)
            notify(suspend(item) ? "ON HOLD" : "ORDER UNAVAILABLE");
        else
            notify(cancel(item) ? "CANCELLED ONE ORDER" : "ORDER UNAVAILABLE");
    } else if (offer.building && offer.phase == Phase::ready) {
        leave_service();
        notify("CLICK A TILE TO PLACE");
    } else {
        notify(order(item) ? "ORDER ACCEPTED" : "ORDER UNAVAILABLE");
    }
}

bool Panel::receive(const MSG& msg, bool engine)
{
    if (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) {
        const auto key = msg.wParam;
        if (key == VK_F4 && battle && harbor() && !Rule->Shroud) {
            if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) find_coast = true;
            return true;
        }
        const int number = game::TrialShortcuts::order_number(int(key));
        const bool use_shield = key == 'F' && shield().enabled();
        if ((!number || number > products()) && key != 'P' && key != 'C' && key != 'H' && !use_shield) return false;
        if (msg.message == WM_KEYUP || (msg.lParam & (1u << 30))) return true;
        current = state();
        if (use_shield) notify(aim_shield());
        else if (key == 'P') {
            const auto& offer = current.offers[int(selected)];
            if (offer.phase == Phase::paused) command(selected, false);
            else notify(suspend(selected) ? "ON HOLD" : "ORDER UNAVAILABLE");
        } else if (key == 'C') {
            notify(cancel(selected) ? "CANCELLED ONE ORDER" : "ORDER UNAVAILABLE");
        } else if (key == 'H') {
            notify(harvest() ? "MINING" : "ORDER UNAVAILABLE");
        } else {
            const auto item = item_at(number - 1);
            command(item, false);
            if (engine && current.offers[int(item)].building) shortcut_site = item;
        }
        return true;
    }
    const bool right = msg.message == WM_RBUTTONDOWN;
    if (msg.message != WM_LBUTTONDOWN && !right && msg.message != WM_MOUSEMOVE) return false;
    mouse_x = short(LOWORD(msg.lParam));
    mouse_y = short(HIWORD(msg.lParam));
    if (msg.message == WM_MOUSEMOVE) return false;
    // Mouse orders use the original gadgets and their own placement mode.
    // Only the number keys use the outline and cell selection below.
    if (engine && mouse_x >= panel_left()) {
        track_icon();
        return false;
    }
    if (engine && (Map.PendingObject || shortcut_site == Item::none)) return false;
    // Main_Loop may have completed an order since we last painted the panel.
    current = state(engine ? shortcut_site : selected);
    if (engine && current.ready != shortcut_site) return false;
    if (mouse_x >= panel_left()) {
        Tools tools{shield().enabled(), repair_key, sell_key};
        if (mouse_y >= tools.top && mouse_y < tools_bottom) {
            const int x = mouse_x - panel_left();
            // Use the same mouse modes as the original sidebar and hotkeys.
            // The map handles picking, repair eligibility and the SELL event.
            if (right) {
                leave_service();
            } else if (tools.contains(repair_x, x)) {
                Map.IsTargettingMode = SUPER_NONE;
                Map.Repair_Mode_Control(-1);
            } else if (tools.contains(tools.sell(), x)) {
                Map.IsTargettingMode = SUPER_NONE;
                Map.Sell_Mode_Control(-1);
            } else if (tools.shields && tools.contains(shield_x, x)) {
                notify(aim_shield());
            }
        } else if (mouse_y >= top && mouse_y < top + products() * row_height())
            command(item_at((mouse_y - top) / row_height()), right);
    } else if (current.ready != Item::none && !service_mode()) {
        if (right) {
            command(current.ready, true);
            shortcut_site = Item::none;
        } else {
            preview();
            if (valid && place(spot_x, spot_y, current.ready)) {
                shortcut_site = Item::none;
                notify("BUILDING PLACED");
            } else notify("CHOOSE ANOTHER TILE");
        }
    } else return false;
    return true;
}

// The cursor marks the corner of the foundation. Use the engine terrain
// picker and the real elevation at each cell on sloping maps.
void Panel::preview()
{
    count = 0;
    valid = false;
    if (current.ready == Item::none || service_mode() ||
        mouse_x < TacticalRect.X || mouse_x >= panel_left() ||
        mouse_y < TacticalRect.Y || mouse_y >= TacticalRect.Y + TacticalRect.Height) return;
    const auto c = TacticalMap->Pixel_To_Cell(Point2D(mouse_x, mouse_y));
    spot_x = c.X;
    spot_y = c.Y;
    valid = can_place(spot_x, spot_y, current.ready);
    const auto& offer = current.offers[int(current.ready)];
    for (int i = 0; i < offer.width; ++i) {
        for (int j = 0; j < offer.height; ++j) {
            SDL_Point p;
            if (count < int(spots.size()) && position(Cell(c.X + i, c.Y + j), p))
                spots[count++] = {float(p.x), float(p.y)};
        }
    }
}

void Panel::outline(SDL_Renderer* renderer, void* data)
{
    auto& self = *static_cast<Panel*>(data);
    const auto* site = self.coast_until > SDL_GetTicks() ? harbor() : nullptr;
    if (!self.count && !site) return;
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
    if (site) {
        auto footprint = [&](int x, int y, int size) {
            SDL_Point pixel;
            if (!position(Cell(x, y), pixel)) return;
            const float cx = float(pixel.x), cy = float(pixel.y) + 15 * (size - 1);
            const float w = size * 30.0f, h = size * 15.0f;
            for (float gap : {1.0f, 2.0f}) {
                SDL_FPoint points[] = {{cx,cy-h+gap}, {cx+w-2*gap,cy}, {cx,cy+h-gap},
                                       {cx-w+2*gap,cy}, {cx,cy-h+gap}};
                SDL_RenderLines(renderer, points, 5);
            }
            // The MCV deploys at the top corner. The original sidebar
            // centres the dock on the cursor, while the panel uses its origin.
            const float y0 = size == 3 && self.center_dock ? cy : float(pixel.y);
            SDL_FRect point{cx-3, y0-3, 6, 6};
            SDL_RenderFillRect(renderer, &point);
        };
        SDL_SetRenderDrawColor(renderer, 255, 205, 75, 255);
        footprint(site->base_x, site->base_y, 2);
        SDL_SetRenderDrawColor(renderer, 64, 205, 255, 255);
        footprint(site->dock_x, site->dock_y, 3);
    }
    if (self.valid) SDL_SetRenderDrawColor(renderer, 91, 244, 176, 255);
    else SDL_SetRenderDrawColor(renderer, 255, 114, 99, 255);
    for (int i = 0; i < self.count; ++i) {
        auto [x, y] = self.spots[i];
        SDL_FPoint points[] = {{x,y-14},{x+28,y},{x,y+14},{x-28,y},{x,y-14}};
        SDL_RenderLines(renderer, points, 5);
    }
    SDL_SetRenderDrawColor(renderer, r, g, b, a);
}

void Panel::draw(pixels::Canvas c, bool paused, const char* note)
{
    using namespace pixels;
    const bool online = game == Game::host || game == Game::guest;
    current = state(selected);
    preview();
    center_dock = false;
    window::set_guide(outline, this);
    c.box(0, 0, c.width, c.height, dark);
    c.box(0, 0, 1, c.height, border);
    c.box(12, 9, 31, 2, cyan);
    const bool training = !battle && engineers();
    const auto sites = training ? engineer_sites() : EngineerSites{};
    const auto title = training ? "ENGINEERS" : naval() ? (battle ? "NAVAL BASE" : "NAVAL TRIAL") :
        battle ? (flight() ? "AIR SUPPORT" : "BASE BATTLE") : (flight() ? "FLIGHT RANGE" : "PRODUCTION");
    c.label(12, 18, title, paper);
    auto line = [&](int y, const char* label, const char* value, Color ink) {
        c.label(12, y, label, muted, 1);
        c.label(155 - 6 * int(std::strlen(value)), y, value, ink, 1);
    };
    char buf[42];
    std::snprintf(buf, sizeof(buf), "%d", current.credits);
    line(48, "CREDITS", buf, amber);
    std::snprintf(buf, sizeof(buf), "%d/%d", current.drain, current.supply);
    line(65, "POWER USED / MAX", buf, current.drain <= current.supply ? cyan : amber);
    const auto own = battle ? base() : Base{};
    if (battle) {
        const bool hide = Rule->Shroud;
        const auto enemy = hide ? Base{} : base(true);
        if (hide) std::snprintf(buf, sizeof(buf), "%d/?", own.buildings);
        else std::snprintf(buf, sizeof(buf), "%d/%d", own.buildings, enemy.buildings);
        line(82, online ? "BASES YOU / FOE" : "BASES YOU / AI", buf, paper);
        if (hide) std::snprintf(buf, sizeof(buf), "%d/?", own.troops);
        else std::snprintf(buf, sizeof(buf), "%d/%d", own.troops, enemy.troops);
        line(99, online ? "ARMY YOU / FOE" : "ARMY YOU / AI", buf, paper);
    } else if (training) {
        std::snprintf(buf, sizeof(buf), "%d/400", sites.health);
        line(82, "RED PLANT HP", buf, paper);
        std::snprintf(buf, sizeof(buf), "%d/2", int(sites.workshop) + int(sites.plant));
        line(99, "CAPTURES", buf, paper);
    } else if (naval()) {
        const int fleet = current.offers[int(Item::boat)].deployed + current.offers[int(Item::ferry)].deployed;
        std::snprintf(buf, sizeof(buf), "%d/%d", fleet, current.enemy_ships);
        line(82, "SHIPS YOU / FOE", buf, paper);
        std::snprintf(buf, sizeof(buf), "%d/%d", current.aboard, current.landed);
        line(99, "ABOARD / ASHORE", buf, paper);
    } else {
        std::snprintf(buf, sizeof(buf), "%d", current.ore);
        line(82, "ORE LEFT", buf, paper);
        std::snprintf(buf, sizeof(buf), "%d", current.cargo);
        line(99, "CARGO", buf, paper);
    }
    const int spacing = row_height();
    const bool compact = spacing < 32;
    const char* detail = nullptr;
    for (int i = 0; i < products(); ++i) {
        const int y = top + i * spacing;
        const auto item = item_at(i);
        const auto& offer = current.offers[int(item)];
        const bool enabled = offer.phase != Phase::locked;
        const Color ink = !enabled ? muted : offer.phase == Phase::ready ? amber : paper;
        c.box(7, y, 154, spacing - 3, selected == item ? rgb(0x20434a) : rgb(0x142933));
        std::snprintf(buf, sizeof(buf), "%d", (i + 1) % 10);
        if (i < 10) c.label(12, y + 5, buf, cyan, 1);
        const auto* type = objects::find_cameo ? product_name(item) : nullptr;
        const auto* image = type ? objects::cameo(type) : nullptr;
        const int label_x = image ? thumbnail(c, y, spacing, image->pixels) : 29;
        c.label(label_x, y + 5, names[int(item)], ink, 1);
        const char* text = phase(item, offer.phase, current);
        if (compact && offer.phase == Phase::ready) std::snprintf(buf, sizeof(buf), "OK");
        else if (compact && offer.phase == Phase::paused) std::snprintf(buf, sizeof(buf), "II");
        else if (compact && offer.count) std::snprintf(buf, sizeof(buf), "x%d", offer.count);
        else std::snprintf(buf, sizeof(buf), "%d", offer.cost);
        c.label(155 - 6 * int(std::strlen(buf)), y + 5, buf, ink, 1);
        if (compact) {
            if (mouse_x >= panel_left() && mouse_y >= y && mouse_y < y + spacing)
                detail = text ? text : "ON MAP";
        } else {
            // At 32 px, leave both 12 px Chinese lines above the progress bar.
            const int line_y = y + (image && spacing == 32 ? 17 : expanded() ? 18 : 21);
            if (image && offer.phase == Phase::funds && i18n::lookup(text).empty())
                text = "NEED CREDITS";
            c.label(image ? label_x : 12, line_y,
                    own.mobile && !enabled ? "D DEPLOY BASE" : text ? text : "ON MAP", muted, 1);
            if (!text || offer.count) {
                std::snprintf(buf, sizeof(buf), "%d", text ? offer.count : offer.deployed);
                c.label(155 - 6 * int(std::strlen(buf)), line_y, buf, ink, 1);
            }
        }
        if (offer.percent)
            c.box(9, y + spacing - 5, 150 * std::clamp(offer.percent, 0, 100) / 100, 2, cyan);
    }
    bool rally = false;
    if (CurrentObject.Count() == 1 && CurrentObject[0]->Fetch_RTTI() == RTTI_BUILDING) {
        auto* b = static_cast<BuildingClass*>(CurrentObject[0]);
        rally = b->House == PlayerPtr && b->Is_Move_Override();
    }
    auto cover = shield();
    if (cover.targeting && (Map.IsSellMode || Map.IsRepairMode || !cover.ready)) {
        Map.IsTargettingMode = SUPER_NONE;
        cover.targeting = false;
    }
    const auto* bridge = battle ? bridge_order_hint() : nullptr;
    const char* message = note ? note : paused ? "PAUSED" :
        cover.targeting ? "TARGET A BUILDING" :
        service_mode() ? (Map.IsRepairMode ? "REPAIR / RIGHT CANCEL" : "SELL / RIGHT CANCEL") :
        notice && SDL_GetTicks() < expires ? notice :
        own.mobile ? "D DEPLOY BASE" : current.ready != Item::none ? "CLICK A TILE TO PLACE" :
        rally ? "CLICK TO SET RALLY" :
        cover.blackout > 0 ? "POWER OUTAGE" :
        training ? sites.hint(current) :
        detail ? detail : bridge ? bridge :
        naval() ? (battle ? "PLACE SHIPYARD IN WATER" : naval_hint(current)) :
        engineers() ? (flight() ? "0 TRAIN ENGINEER" : "8 TRAIN ENGINEER") :
        expanded() ? "1-9 ORDER / H MINE" : "1-7 ORDER / H MINE";
    c.label(12, 453, message, amber, 1);
    if (repair_key.empty()) {
        using ra2::game::Shortcuts;
        const auto keys = Shortcuts::capture();
        repair_key = ra2::game::panel_key(keys, "ToggleRepair");
        sell_key = ra2::game::panel_key(keys, "ToggleSell");
    }
    Tools tools{cover.enabled(), repair_key, sell_key};
    tools.draw(c, repair_x, "Repair", repair_key, Map.IsRepairMode);
    tools.draw(c, tools.sell(), "Sell", sell_key, Map.IsSellMode);
    if (tools.shields) {
        const int ticks = cover.blackout > 0 ? cover.blackout : cover.recharge;
        const int seconds = std::clamp((ticks + TICKS_PER_SECOND - 1)/TICKS_PER_SECOND, 0, 999);
        std::snprintf(buf, sizeof(buf), "%s %dS", cover.blackout > 0 ? "!" : "F", seconds);
        tools.draw(c, shield_x, "Shield", !cover.present ? "F --" : cover.ready ? "F" : buf, cover.targeting || cover.ready);
    }
    c.label(12, online ? 510 : 508, harbor() ? "A ARMY / F4 COAST" : battle ? "A ARMY / TAB BASE" : "P HOLD / C CANCEL", paper, 1);
    c.label(12, online ? 525 : 521, battle ? "P HOLD C CANCEL H MINE" : "SPACE PAUSE / PLAY", paper, 1);
    if (online) {
        c.label(12, 540, ra2::game::LanChat::beacon_hint(), muted, 1);
        c.label(12, 555, "F12 OR ESC TO LEAVE", paper, 1);
        const auto& seats = ra2::game::LanLobby::get()->seats;
        constexpr unsigned colors[] = {0xf88879, 0x77b5fa, 0x6fd68b, 0xf2d476,
                                       0xffae61, 0xff9dc9, 0x55def2, 0xc995fc};
        c.label(12, 570, seats.label(), rgb(colors[seats.local]), 1);
        c.label(12, 585, ra2::game::LanChat::hint(), muted, 1);
    } else {
        c.label(12, 534, battle ? "SPACE PAUSE  ESC MENU" : "ESC  GAME OPTIONS", paper, 1);
        c.label(12, 547, "R RESTART  F12 EXIT", paper, 1);
        c.label(12, 560, "F5/F9 QUICK SAVE/LOAD", paper, 1);
        c.label(12, 573, "F7 SAVE   F8 LOAD", paper, 1);
        c.label(12, 586, "F6/F10 DISK SAVE/LOAD", muted, 1);
    }
}

namespace {
bool click(const Coord& where, Uint8 which = SDL_BUTTON_LEFT)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(where, p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y}, which);
}

bool hold_ctrl(bool down)
{
    SDL_Event key{};
    key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    key.key.scancode = SDL_SCANCODE_LCTRL;
    key.key.down = down;
    return SDL_PushEvent(&key);
}
}

// The restarted game has no other income or damage sources. Use a real
// force-fire order to damage the workshop before repairing and selling it.
bool Exercise::service(const State& s)
{
    using events::push_key;
    const Cell site(19, 17), rally(22, 26);
    auto* shop = Map[site].Cell_Building();
    auto* hub = Map[Cell(16, 18)].Cell_Building();
    auto* vehicle = Units.Count() ? Units[0] : nullptr;
    auto next = [&] { ++action; frame = s.frame; };
    auto button = [](int x) { return events::push_click(SDL_Point{panel_left() + x + 20, tools_y + 12}); };
    auto exit_mode = [&] { return click(Map[rally].Center_Coord(), SDL_BUTTON_RIGHT); };
    if (s.frame > 900) return false;
    switch (action) {
    case 0: if (s.frame == 4) {
        next();
        return !shop && hub && !vehicle && !s.offers[int(Item::refinery)].deployed &&
               s.credits == 15000 && s.ore == 48 && push_key(SDL_SCANCODE_2);
    } break;
    // The buttons take precedence over placement. Right-click leaves the
    // mode without cancelling the completed building.
    case 1: if (s.ready == Item::workshop) { next(); return button(repair_x); } break;
    case 2: next(); return Map.IsRepairMode && !Map.IsSellMode && button(sell_x);
    case 3: next(); return Map.IsSellMode && !Map.IsRepairMode && exit_mode();
    case 4: if (s.frame >= frame + 4) {
        next();
        return !Map.IsSellMode && s.ready == Item::workshop && click(Map[site].Center_Coord());
    } break;
    case 5: if (shop && shop->Can_Demolish()) { next(); return click(shop->Center_Coord()); } break;
    case 6: if (s.frame >= frame + 5) {
        next();
        return shop && shop->IsSelected && click(Map[rally].Center_Coord());
    } break;
    case 7: if (s.frame >= frame + 5) {
        next();
        return shop && shop->ArchiveTarget == &Map[rally] && push_key(SDL_SCANCODE_4);
    } break;
    case 8: if (vehicle && !vehicle->IsInLimbo && vehicle->Get_Cell() == rally && !vehicle->NavCom) {
        next();
        return click(vehicle->Center_Coord());
    } break;
    case 9: if (s.frame >= frame + 5) {
        next();
        return vehicle && vehicle->IsSelected && hold_ctrl(true);
    } break;
    case 10: next(); return shop && click(shop->Center_Coord());
    case 11: if (s.frame >= frame + 4) { next(); return hold_ctrl(false); } break;
    case 12: if (shop && shop->Strength < 400) { next(); return push_key(SDL_SCANCODE_S); } break;
    case 13: if (s.frame >= frame + 6) {
        next();
        return shop && shop->Can_Repair() && s.credits == 14560 && push_key(SDL_SCANCODE_K);
    } break;
    case 14: if (s.frame >= frame + 4) {
        next();
        return Map.IsRepairMode && shop && click(shop->Center_Coord());
    } break;
    case 15: if (shop && shop->IsRepairing) { next(); return exit_mode(); } break;
    case 16: if (shop && !shop->IsRepairing && shop->Strength == 400) {
        next();
        after_sale = s.credits + shop->Refund_Amount();
        return !Map.IsRepairMode && s.credits < 14560 && after_sale > s.credits && push_key(SDL_SCANCODE_L);
    } break;
    // Clicking the unsellable yard must leave it intact.
    case 17: if (s.frame >= frame + 4) {
        next();
        return Map.IsSellMode && hub && !hub->Can_Demolish() && click(hub->Center_Coord());
    } break;
    case 18: if (s.frame >= frame + 6) {
        next();
        return shop && hub && Map.IsSellMode && click(shop->Center_Coord());
    } break;
    case 19: if (!shop && s.frame > frame + 40) {
        next();
        return hub && vehicle && s.credits == after_sale && !s.drain && exit_mode();
    } break;
    case 20: if (s.frame >= frame + 5) {
        ++stage;
        return !Map.IsSellMode && push_key(SDL_SCANCODE_F12);
    } break;
    }
    return true;
}

// Use real SDL key and mouse events for all orders, including an invalid site.
bool Exercise::input(bool paused, int saved)
{
    using events::push_key;
    const auto s = state();
    const auto& post = s.offers[int(Item::barracks)];
    auto place_at = [](int x, int y) {
        SDL_Point p;
        return position(Cell(x, y), p) && events::push_click(p);
    };
    auto select = [](Item item) {
        return events::push_click(SDL_Point{panel_left() + 60, top + step_y * int(item) + 10});
    };
    auto built = [&](Item item) { return s.offers[int(item)].deployed > 0; };
    if (s.frame > 1450) return false;
    switch (stage) {
    case 0: if (s.frame == 4) { ++stage; return s.credits == 15000 && s.ore == 48 && push_key(SDL_SCANCODE_1); } break;
    case 1: if (s.frame == 20) { ++stage; return post.phase == Phase::working && push_key(SDL_SCANCODE_P); } break;
    case 2: if (s.frame == 28) { ++stage; return post.phase == Phase::paused && select(Item::barracks); } break;
    case 3: if (s.ready == Item::barracks) { ++stage; frame = s.frame; return place_at(16, 18); } break;
    case 4: if (s.frame >= frame + 3) { ++stage; return s.ready == Item::barracks && place_at(13, 19); } break;
    case 5: if (built(Item::barracks)) { ++stage; return select(Item::workshop); } break;
    case 6: if (s.ready == Item::workshop) { ++stage; return place_at(19, 17); } break;
    case 7: if (built(Item::workshop)) { ++stage; return push_key(SDL_SCANCODE_5); } break;
    case 8: if (s.ready == Item::refinery) { ++stage; return place_at(16, 22); } break;
    case 9: if (built(Item::refinery)) { ++stage; frame = s.frame; } break;
    case 10: if (s.frame >= frame + 26) {
        ++stage;
        return s.drain == 130 && s.credits == 14280 && select(Item::infantry) && push_key(SDL_SCANCODE_4);
    } break;
    case 11: if (s.frame >= frame + 44) {
        ++stage;
        return s.offers[int(Item::infantry)].count && s.offers[int(Item::vehicle)].count && push_key(SDL_SCANCODE_SPACE);
    } break;
    case 12: ++stage; return paused && push_key(SDL_SCANCODE_F5);
    case 13: ++stage; return saved == s.frame && push_key(SDL_SCANCODE_SPACE);
    case 14: if (s.frame == saved + 35) { ++stage; return push_key(SDL_SCANCODE_F9); } break;
    case 15: ++stage; return saved == s.frame && paused && built(Item::refinery) && push_key(SDL_SCANCODE_SPACE);
    case 16: if (built(Item::vehicle) && built(Item::infantry) && built(Item::harvester) &&
                 s.ore + s.cargo < 48 && s.credits >= 14140) {
        ++stage;
        return push_key(SDL_SCANCODE_R);
    } break;
    case 17:
        if (service(s)) return true;
        std::fprintf(stderr, "ra2: workshop test failed at step %d, frame %d\n", action, s.frame);
        return false;
    }
    return true;
}
}
