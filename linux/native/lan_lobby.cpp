// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_lobby.h"
#include "team_labels.h"
#include "lan_save.h"
#include "connection_port.h"
#include "lan_mission_test.h"
#include "input_events.h"
#include "window.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_rect.h"
#include "rect.h"
#include "_rules.h"
#include "ccini.h"
#include "rules.h"
#include "msgloop.h"
#include "session.h"

namespace ra2::game {
namespace {
// Credits are 1..10 lots of 5000. Keep the high byte for group sizes.
constexpr unsigned repack = 1, eliminate = 2, crates = 4, money = 0x78;
constexpr unsigned sentry = 1u << 7, resume = 1u << 8;
// Bits 9..14 were zero in older announcements. The presence bit distinguishes
// an explicit zero starting force and disabled allied building from no hints.
constexpr unsigned units_shift = 9, units_mask = 15u << units_shift, ally_build = 1u << 13, army_info = 1u << 14;
// Bit 15 was zero in older games. Cable offers carry it in Credits too,
// independently of the army hints moved into the serial scenario fields.
constexpr unsigned sites = 1u << 15;
constexpr unsigned fleet = 1u << 16, air = 1u << 21, cover = 1u << 22, engineer = 1u << 23;
constexpr unsigned details = 1u << 20, base = 1u << 19, fog = 1u << 18, shroud = 1u << 17;
constexpr int button_x = 92, button_y = 448, button_w = 276, button_h = 48;
}

LanLobby::LanLobby(bool server, unsigned number, bool battle, bool exercise)
    : host(server), bases(battle), testing(exercise), port(number), screen(VisibleRect.Width * VisibleRect.Height, pixels::dark), seats(LanSeats::read(server, battle))
{
    // Keep the map's original waypoint numbers after generating the seat order.
    if (const auto* text = std::getenv("RA2_TRIAL_STARTS")) {
        for (int i = 0; i < seats.total() && *text >= '1' && *text <= '8'; ++i) {
            positions[i] = *text - '0';
            if (text[1] != ',') break;
            text += 2;
        }
    }
    current = this;
}

LanLobby::~LanLobby()
{
    if (visible) window::set_panel(nullptr);
    current = nullptr;
}

bool LanLobby::test(const char* action) const
{
    const char* scenario = testing ? std::getenv("RA2_TEST_LAN_END") : nullptr;
    return scenario && !std::strcmp(scenario, action);
}

int LanLobby::starts() const
{
    if (seats.total() == 2) return positions[0] * 256 + positions[1];
    // Each start is 1..8. Keep the built-in numbering at zero so ordinary
    // group announcements still use only the seat number in the slot field.
    unsigned result = 0;
    for (int i = 0; i < seats.total(); ++i)
        result |= unsigned(positions[i] ^ (i + 1)) << (4 * i);
    return int(result);
}

unsigned LanLobby::army_flags(unsigned units, bool build_off_ally)
{
    return army_info | ((units << units_shift) & units_mask) | (build_off_ally ? ally_build : 0);
}

unsigned LanLobby::options(bool include_army) const
{
    const bool navy = bases && RuleINI && RuleINI->Is_Present("Dock", "Naval");
    const bool planes = bases && RuleINI && RuleINI->Is_Present("AircraftTypes", "0");
    const bool shields = bases && RuleINI && RuleINI->Is_Present("SuperWeaponTypes", "0");
    const bool capture = bases && RuleINI && RuleINI->Is_Present("General", "Engineer");
    const bool defenses = bases && RuleINI && RuleINI->Is_Present("Watch", "Primary");
    const bool tech_sites = bases && RuleINI && RuleINI->Is_Present("Revenue", "ProduceCashAmount");
    const auto* save = LanSave::current();
    return details | (save && save->restoring() ? resume : 0) |
           (navy ? fleet : 0) | (planes ? air : 0) | (shields ? cover : 0) | (capture ? engineer : 0) |
           (bases ? base : 0) | (Rule->FogOfWar ? fog : 0) |
           (Rule->Shroud ? shroud : 0) | ((unsigned(Rule->MPMoney / 5000) << 3) & money) |
           (defenses ? sentry : 0) | (tech_sites ? sites : 0) |
           (bases && include_army ? army_flags(Session.Options.UnitCount, Session.Options.BuildOffAlly) : 0) |
           (bases && Session.Options.MCVRedeploy ? repack : 0) |
           (bases && !Session.Options.ShortGame ? eliminate : 0) |
           (bases && Session.Options.Goodies ? crates : 0);
}

LanNotice LanLobby::mismatch(unsigned peer_options, int peer_starts, bool other_map) const
{
    if (peer_options & details) {
        const unsigned differences = options() ^ peer_options;
        if (differences & base) return LanNotice::mode;
        if (other_map && starts() != peer_starts) return LanNotice::starts;
        if (differences & (fog | shroud)) return LanNotice::visibility;
        if (differences & money) return LanNotice::credits;
        if (bases && (peer_options & army_info)) {
            if (differences & units_mask) return LanNotice::starting_units;
            if (differences & ally_build) return LanNotice::build_off_ally;
        }
        if (differences & crates) return LanNotice::crates;
        if (differences & repack) return LanNotice::redeploy;
        if (differences & eliminate) return LanNotice::destroy_all;
        if (differences & fleet) return LanNotice::navy;
        if (differences & air) return LanNotice::aircraft;
        if (differences & cover) return LanNotice::shields;
        if (differences & sites) return LanNotice::tech_sites;
        if (differences & engineer) return LanNotice::engineers;
        if (differences & sentry) return LanNotice::sentry;
        // The session fingerprint already compares frame, checksum and speed.
        if (!other_map && ((differences | peer_options) & resume)) return LanNotice::progress;
    }
    return other_map ? LanNotice::map : LanNotice::settings;
}

bool LanLobby::receive(const MSG& msg)
{
    if (!visible || msg.hwnd != MainWindow) return false;
    if (msg.message == WM_KEYDOWN) {
        if (msg.wParam == VK_ESCAPE || msg.wParam == VK_F12 ||
            (notice != LanNotice::none && msg.wParam == VK_RETURN)) closed = true;
        return true;
    }
    if (msg.message == WM_CLOSE) { closed = true; return true; }
    if (msg.message == WM_LBUTTONDOWN) {
        int x = LOWORD(msg.lParam) - (VisibleRect.Width - 800)/2;
        int y = HIWORD(msg.lParam) - (VisibleRect.Height - 600)/2;
        if (x >= button_x && x < button_x + button_w && y >= button_y && y < button_y + button_h)
            closed = true;
        return true;
    }
    return msg.message == WM_KEYUP || msg.message == WM_LBUTTONUP ||
           msg.message == WM_RBUTTONDOWN || msg.message == WM_RBUTTONUP;
}

bool LanLobby::draw(unsigned seconds)
{
    using namespace pixels;
    const bool waiting = notice == LanNotice::none;
    const bool disconnected = notice == LanNotice::left || notice == LanNotice::disconnected;
    const int w = VisibleRect.Width, h = VisibleRect.Height;
    Canvas c{screen.data() + (h - 600)/2*w + (w - 800)/2, w, 800, 600};
    c.box(0, 0, 800, 600, dark);
    c.box(92, 96, 54, 4, waiting ? cyan : amber);
    c.label(92, 122, bases ? "BASE BATTLE" : "SCOUT TRIAL", paper, 4);
    const bool group = seats.total() > 2;
    c.label(92, 182, waiting ? group ? "WAITING FOR PLAYERS" : host ? "WAITING FOR BLUE" : "LOOKING FOR RED" :
            lan_message(notice), waiting ? cyan : amber);
    c.label(92, 222, seats.label(), muted);
    char value[32];
    std::snprintf(value, sizeof(value), serial_port(port) ? "COM%u  38400" : "UDP %u", port);
    c.label(364, 222, value, muted);
    if (waiting) {
        std::snprintf(value, sizeof(value), "%u S", seconds);
        c.label(628, 222, value, muted);
    }
    if (const auto* save = LanSave::current(); save && save->restoring()) {
        std::snprintf(value, sizeof(value), "F6  #%d", save->saved_frame());
        c.label(540, 222 + 19, value, cyan, 1);
    }
    c.box(92, 262, 616, 1, border);
    auto option = [&](int x, int y, const char* field, int amount) {
        c.label(x, y, field, muted, 1);
        std::snprintf(value, sizeof(value), "%d", amount);
        c.label(x, y + 22, value, paper);
    };
    if (group) {
        option(92, 286, "PLAYERS", seats.total());
        option(236, 286, "YOUR START", positions[seats.local]);
    } else {
        option(92, 286, "RED START", positions[0]);
        option(236, 286, "BLUE START", positions[1]);
    }
    if (bases) {
        const unsigned enabled = options();
        if (enabled & sentry) c.label(634, 245, "Sentry", cyan, 1);
        if (enabled & crates) c.label(380, 245, "Bonus crates", cyan, 1);
        if (enabled & repack) c.label(92, 245, "Redeploy MCV", cyan, 1);
        if (enabled & eliminate) c.label(236, 245, "Destroy all", cyan, 1);
        if (enabled & air) c.label(92, 340, "Enable aircraft", cyan, 1);
        if (enabled & cover) c.label(236, 340, "Building shield", cyan, 1);
        if (enabled & engineer) c.label(380, 340, "Engineers", cyan, 1);
        if (enabled & fleet) c.label(540, 340, "Enable navy", cyan, 1);
        if ((enabled & fleet) && RuleINI->Get_Bool("TrialLanding", "Enabled", false) &&
            !std::getenv("RA2_TRIAL_ISLANDS"))
            c.label(634, 340, "Strait", cyan, 1);
        if (enabled & sites) c.label(634, 340, "Tech sites", cyan, 1);
        option(380, 286, "STARTING CREDITS", Rule->MPMoney);
        option(406, 454, "STARTING UNITS", Session.Options.UnitCount);
        c.label(560, 454, "Build off allies", muted, 1);
        c.label(560, 476, Session.Options.BuildOffAlly ? "Yes" : "No", paper);
        c.label(540, 286, "MAP VISIBILITY", muted, 1);
        c.label(540, 308, Rule->FogOfWar ? "Fog of war" : Rule->Shroud ? "Shroud" : "Full map", paper);
    }
    if (disconnected) {
        c.label(92, 372, "RETURN TO THE MENU TO PLAY AGAIN", paper);
    } else if (group) {
        constexpr const char* names[] = {"1 RED", "2 BLUE", "3 GREEN", "4 YELLOW",
                                         "5 ORANGE", "6 PINK", "7 CYAN", "8 PURPLE"};
        const bool large = seats.total() > 4;
        const auto teams = team_code();
        for (int i = 0; i < seats.total(); ++i) {
            const int x = 92 + 154 * (i % 4), y = large ? 365 + 32 * (i / 4) : 372;
            const bool ai = i >= seats.count;
            c.label(x, y, names[i], ai ? paper : (present & (1u << i)) ? cyan : muted, large ? 1 : 2);
            if (ai) c.label(x + (large ? 60 : 105), y, "AI", amber, 1);
            if (teams) c.label(x, large ? y + 14 : 392, team_label(team_at(teams, i) + 1).name, paper, 1);
        }
        c.label(92, large ? 429 : teams ? 416 : 405, "CONNECTED PLAYERS ARE HIGHLIGHTED", muted, 1);
    } else {
        c.label(92, 372, serial_port(port) ? "DIRECT CABLE / TWO PLAYERS" :
                host ? "BLUE MUST JOIN ON THIS PORT" : "RED MUST HOST ON THIS PORT", paper);
        c.label(92, 405, "BOTH PLAYERS MUST CHOOSE THE SAME MAP AND SETTINGS", muted, 1);
    }
    c.box(button_x, button_y, button_w, button_h, border);
    c.box(button_x + 1, button_y + 1, button_w - 2, button_h - 2, rgb(0x20353f));
    c.label(button_x + 20, button_y + 17, waiting ? "ESC CANCEL" : "ENTER / ESC BACK", cyan);
    window::set_panel(screen.data(), w, h);
    return window::repaint();
}

bool LanLobby::tick(unsigned milliseconds)
{
    const unsigned seconds = (milliseconds + 999) / 1000;
    if (last == seconds) return true;
    const bool first = last == ~0u;
    last = seconds;
    if (!draw(seconds)) return false;
    if (testing && !first && milliseconds < 59000 && !host && (present & 1u) && test("cancel-seated"))
        return events::push_key(SDL_SCANCODE_ESCAPE);
    if (first && testing) {
        if (test("cancel")) return events::push_key(SDL_SCANCODE_ESCAPE);
        if (test("cancel-f12")) return events::push_key(SDL_SCANCODE_F12);
        if (test("cancel-click")) return events::push_click(SDL_Point{button_x + 20, button_y + 20});
        if (test("cancel-close")) {
            SDL_Event close{};
            close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
            return SDL_PushEvent(&close);
        }
    }
    return true;
}

int LanLobby::finish(int code)
{
    if (cancelled()) {
        if (testing) std::puts("ra2: LAN wait cancelled");
        return 0;
    }
    if (!code || !MainWindow) return code;
    if (lan_message(LanNotice(code))) notice = LanNotice(code);
    if (notice == LanNotice::none) notice = LanNotice::failed;
    visible = true;
    window::set_guide(nullptr);
    SetWindowTextA(MainWindow, i18n::translate(lan_message(notice)));
    if (!draw(0)) return 1;
    std::fprintf(stderr, "ra2: LAN %d - %s\n", int(notice), i18n::translate(lan_message(notice)));
    if (testing && !events::push_key(host ? SDL_SCANCODE_RETURN : SDL_SCANCODE_ESCAPE)) return 1;
    while (MainWindow && !closed) {
        Windows_Message_Handler();
        if (testing && !closed) return 1;
        SDL_Delay(16);
    }
    return int(notice);
}
} // namespace ra2::game
