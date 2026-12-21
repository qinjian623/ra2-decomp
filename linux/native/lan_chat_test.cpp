// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_chat.h"
#include <cstdlib>
#include "lan_lobby.h"
#include "lan_mission_test.h"
#include "input_events.h"
#include "../window/owner_input_probe.h"
#include "globals.h"
#include "msgloop.h"
#include "session.h"
#include "base_mission_test.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "_rect.h"
#include "_tactica.h"
#include "tactical.h"
#include "beacon.h"
#include "house.h"
#include "techno.h"

extern BeaconManagerClass BeaconManager;

#define CHAT_CHECK(x) do { if (!(x)) { std::fprintf(stderr,"chat:%d: %s (%s)\n",__LINE__,#x,SDL_GetError()); return false; } } while (false)

namespace ra2::game {
namespace {
// Fill an edit to two UTF-16 units below its limit. One supplementary
// character fits exactly, but an overflowing one cannot split or let its
// following character slip through. Keep these drafts local.
bool check_chat_limit(HWND entry, int units)
{
    using namespace window::probe;
    const std::string prefix = std::string(units - 3, 'A') + "桥";
    CHAT_CHECK(SetWindowTextA(entry, prefix.c_str()));
    commit("𠀀尾");
    Windows_Message_Handler();
    CHAT_CHECK(wide_title(entry) == prefix + "𠀀");
    press(SDL_SCANCODE_BACKSPACE);
    commit("岸𠀀尾");
    Windows_Message_Handler();
    CHAT_CHECK(wide_title(entry) == prefix + "岸");
    press(SDL_SCANCODE_A, true);
    press(SDL_SCANCODE_BACKSPACE);
    Windows_Message_Handler();
    CHAT_CHECK(GetFocus() == entry && GetWindowTextLengthA(entry) == 0);
    return true;
}
} // namespace

bool LanChat::exercise_beacons(int local)
{
    using namespace window::probe;
    constexpr char caption[] = "桥头集合 75% 南岸高地 东岸河谷 进攻队𠀀";
    const bool sender = local == 1;
    const bool visible = local != 0;
    auto* pin = BeaconManager.Beacons[1][0];
    auto label = captions[1][0].window;
    auto click = [](Coord spot) {
        Point2D p;
        return TacticalMap->Coord_To_Pixel(spot, p) &&
               events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y});
    };
    if (Frame == 202) CHAT_CHECK(events::push_key(SDL_SCANCODE_HOME));
    if ((Frame == 205 && !sender) || (Frame == 208 && local == 2))
        CHAT_CHECK(events::push_key(SDL_SCANCODE_TAB));
    if (sender && Frame == 213) {
        CHAT_CHECK(BeaconManager.BeaconFrameCount == 24);
        CHAT_CHECK(events::push_key(SDL_SCANCODE_B));
    }
    if (sender && Frame == 216) {
        CHAT_CHECK(Map.PlaceBeaconMode);
        const auto base = factory::base_at(1);
        CHAT_CHECK(click(Map[Cell(base.x + 3, base.y)].Center_Coord()));
    }
    if (sender && Frame == 222) {
        CHAT_CHECK(!Map.PlaceBeaconMode && pin && pin->VisibleToPlayer());
        CHAT_CHECK(click(pin->BeaconCoord));
    }
    if (sender && Frame == 227) {
        CHAT_CHECK(pin && pin->IsFlashing);
        press(SDL_SCANCODE_RETURN);
        Windows_Message_Handler();
        CHAT_CHECK(entry && editing_beacon == 0 && GetFocus() == entry);
        CHAT_CHECK(check_chat_limit(entry, 24));
        commit(caption);
        press(SDL_SCANCODE_RETURN);
        Windows_Message_Handler();
        CHAT_CHECK(!entry && !Session.Messages.Is_Edit() && !pin->IsFlashing);
    }
    // Beacons are immediate messages, not lockstep orders. A sender can
    // already be several ticks ahead of the receiver, especially in fog.
    // Check the visible text throughout its lifetime, including the frames
    // before and after the sender's edit, rather than at a single tick.
    if (!visible) CHAT_CHECK(!pin && !label);
    if (visible && label) {
        CHAT_CHECK(pin && pin->VisibleToPlayer());
        char line[128]{};
        CHAT_CHECK(GetWindowTextA(label, line, sizeof(line)) && !std::strcmp(line, caption));
        if (beacon_caption_frame < 0) {
            beacon_caption_frame = Frame;
            std::printf("ra2: beacon caption on seat %d at frame %d\n", local + 1, Frame);
        }
    }
    if (sender && Frame == 280) CHAT_CHECK(label && pin && click(pin->BeaconCoord));
    if (sender && Frame == 285) {
        CHAT_CHECK(pin && pin->IsFlashing);
        CHAT_CHECK(events::push_key(SDL_SCANCODE_DELETE));
    }
    if (Frame == 330) {
        CHAT_CHECK((beacon_caption_frame >= 0) == visible);
        CHAT_CHECK(!pin && !label && !BeaconManager.AllocatedCount);
        CHAT_CHECK(events::push_key(SDL_SCANCODE_HOME));
        std::printf("ra2: beacon recipient %d OK\n", int(visible));
        std::fflush(stdout);
    }
    return true;
}

// One player proposes, another accepts by mouse and later breaks the
// alliance. Until acceptance, the requester's team chat must remain local.
bool LanChat::exercise_alliances(int local)
{
    using namespace window::probe;
    constexpr int blue = 1, green = 2;
    auto request = Houses[blue]->Is_Ally(Houses[green]);
    auto answer = Houses[green]->Is_Ally(Houses[blue]);
    if (Frame == 136 || Frame == 197 || Frame == 277) {
        // Both the requester and the recipient count each other as enemies
        // until the invitation is accepted. The third seat always sees both.
        int buildings = 0;
        for (int i = 0; i < 3; ++i) {
            if (i == local || (Frame == 197 && local != 0 && i != 0)) continue;
            const auto other = factory::base_at(i);
            CHAT_CHECK(other.deployed);
            buildings += other.buildings;
        }
        CHAT_CHECK(factory::base(true).buildings == buildings);
    }
    if (Frame == 111 && local == blue) {
        press(SDL_SCANCODE_F3, true); // Ctrl+F3 must leave the panel closed.
        press(SDL_SCANCODE_F3);
        press(SDL_SCANCODE_3);
        press(SDL_SCANCODE_ESCAPE);
        Windows_Message_Handler();
    }
    if (Frame == 136) {
        CHAT_CHECK(request && !answer);
        if (local == green) CHAT_CHECK(!std::strcmp(beacon_hint(), "B BEACON  F3 REQUEST"));
    }
    if (local == blue && (Frame == 140 || Frame == 208)) {
        press(SDL_SCANCODE_RETURN, true);
        Windows_Message_Handler();
        CHAT_CHECK(entry && allies_only);
        commit(Frame == 140 ? "待确认" : "已结盟");
        press(SDL_SCANCODE_RETURN);
        Windows_Message_Handler();
        CHAT_CHECK(!entry);
    }
    if (Frame >= 140 && Frame < 275 && local != blue) {
        for (const auto& line : shown) {
            CHAT_CHECK(line.find("[Team] 待确认") == std::string::npos);
            if (line.find("[Team] 已结盟") != std::string::npos) alliance_seen = true;
        }
        CHAT_CHECK(local == green || !alliance_seen);
    }
    if (Frame == 157 && local == green) {
        press(SDL_SCANCODE_F3);
        CHAT_CHECK(events::push_click(SDL_Point{VisibleRect.Width - 80, 138}));
        press(SDL_SCANCODE_F3);
        Windows_Message_Handler();
    }
    if (Frame == 197) CHAT_CHECK(request && answer);
    if (Frame == 237 && local == green) {
        CHAT_CHECK(alliance_seen);
        press(SDL_SCANCODE_F3);
        press(SDL_SCANCODE_2);
        press(SDL_SCANCODE_F3);
        Windows_Message_Handler();
    }
    if (Frame == 277) {
        CHAT_CHECK(!request && !answer);
        std::printf("ra2: alliance request, acceptance, team chat and break OK\n");
        std::fflush(stdout);
    }
    // The infantry fixture has one rifleman per player by tick 310. After
    // the alliance ends, Ctrl+3 must group him without inviting green again.
    if (!Session.Options.UnitCount && !factory::flight()) {
        if (Frame == 320 && local == blue) {
            press(SDL_SCANCODE_A);
            press(SDL_SCANCODE_F3);
            Windows_Message_Handler();
        }
        if ((Frame == 325 || Frame == 332) && local == blue) {
            CHAT_CHECK(CurrentObject.Count() == 1 && CurrentObject[0]->Is_Foot());
            auto* unit = static_cast<TechnoClass*>(CurrentObject[0]);
            CHAT_CHECK(unit->House == PlayerPtr && unit->IsSelected);
            if (Frame == 325) {
                CHAT_CHECK(unit->Group != 2);
                CHAT_CHECK(events::push_group(SDL_SCANCODE_3, SDL_SCANCODE_LCTRL, SDL_KMOD_CTRL));
            } else {
                CHAT_CHECK(unit->Group == 2);
                press(SDL_SCANCODE_F3);
                Windows_Message_Handler();
            }
        }
        // Give any accidental ALLY event time to reach all three peers.
        if (Frame >= 325 && Frame <= 365) CHAT_CHECK(!request && !answer);
    }
    return true;
}

bool LanChat::check_names() const
{
    const auto seats = LanLobby::get()->seats;
    if (auto* expected = std::getenv("RA2_TEST_LAN_NAMES")) {
        std::string received_names;
        for (int i = 0; i < seats.count; ++i) {
            if (i) received_names += ',';
            received_names += display_names[i];
        }
        CHAT_CHECK(received_names == expected);
        for (std::size_t i = seats.count; i < display_names.size(); ++i)
            CHAT_CHECK(display_names[i].empty());
        std::puts("ra2: live LAN names in seat order OK");
    }
    return true;
}

bool LanChat::exercise(bool host)
{
    using namespace window::probe;
    const auto seats = LanLobby::get()->seats;
    constexpr const char* lines[] = {"红队准备𠀀 KML 100%", "蓝队准备 & 2𠀀", "绿队准备 3", "黄队准备 4",
                                     "橙队准备 5", "粉队准备 6", "青队准备 7", "紫队准备 8"};
    auto sender = [&](int seat) -> std::string {
        if (display_names[seat].empty()) return seats.name(seat);
        return "[" + std::to_string(seat + 1) + "] " + display_names[seat];
    };
    const char* mine = lines[seats.local];
    CHAT_CHECK(host == (seats.local == 0));
    if (Frame == 1 && !sent) {
        sent = true;
        const auto enter = [&] {
            press(SDL_SCANCODE_RETURN);
            Windows_Message_Handler();
            return entry && GetFocus() == entry && SDL_TextInputActive(window::desktop().sdl);
        };
        CHAT_CHECK(enter());
        if (host) CHAT_CHECK(check_chat_limit(entry, 96));
        const auto before = window::probe::pixels(entry, 4, 3, 44, 18);
        SDL_Event composing{};
        composing.type = SDL_EVENT_TEXT_EDITING;
        composing.edit.windowID = id();
        composing.edit.text = "hong";
        CHAT_CHECK(SDL_PushEvent(&composing));
        press(SDL_SCANCODE_RETURN);
        Windows_Message_Handler();
        CHAT_CHECK(entry && window::composing(entry) && !GetWindowTextLengthA(entry));
        CHAT_CHECK(before != window::probe::pixels(entry, 4, 3, 44, 18));
        commit("草稿");
        press(SDL_SCANCODE_ESCAPE);
        Windows_Message_Handler();
        CHAT_CHECK(!entry && !Session.Messages.Is_Edit());
        CHAT_CHECK(enter());
        press(SDL_SCANCODE_K);
        press(SDL_SCANCODE_L);
        press(SDL_SCANCODE_M);
        press(SDL_SCANCODE_D);
        press(SDL_SCANCODE_1);
        commit(mine);
        commit("删");
        press(SDL_SCANCODE_BACKSPACE);
        Windows_Message_Handler();
        char line[512]{};
        CHAT_CHECK(!window::composing(entry) && GetWindowTextA(entry, line, sizeof(line)));
        CHAT_CHECK(!std::strcmp(line, mine));
        press(SDL_SCANCODE_RETURN);
        Windows_Message_Handler();
        CHAT_CHECK(!entry && !Session.Messages.Is_Edit() && GetFocus() == MainWindow);
        CHAT_CHECK(!SDL_TextInputActive(window::desktop().sdl));
    }
    if (!received && Frame > 1) {
        unsigned seen = 0;
        for (auto h : rows) {
            if (!h) continue;
            char line[512]{};
            CHAT_CHECK(GetWindowTextA(h, line, sizeof(line)));
            for (int i = 0; i < seats.count; ++i)
                if (std::string(line).find(sender(i) + ":" + lines[i]) == 0)
                    seen |= 1u << i;
        }
        if (seen == (1u << seats.count) - 1) {
            received = true;
            std::puts("ra2: Chinese LAN chat, Enter, Esc, composition and shortcuts OK");
            std::fflush(stdout);
        }
    }
    CHAT_CHECK(received || Frame < 80);
    if (Frame == 98 && !host && LanLobby::get()->test("speed")) {
        bool change = false;
        for (const auto& line : shown)
            if (line.find("调整了游戏速度") != std::string::npos ||
                line.find("changed the game speed") != std::string::npos) change = true;
        CHAT_CHECK(change);
    }
    if (Frame == 90 && !team_sent) {
        team_sent = true;
        press(SDL_SCANCODE_RETURN, true);
        Windows_Message_Handler();
        if (Session.Type == GAME_NULL_MODEM) {
            CHAT_CHECK(!entry && !Session.Messages.Is_Edit());
            return true;
        }
        CHAT_CHECK(entry && allies_only && GetFocus() == entry);
        if (host) CHAT_CHECK(check_chat_limit(entry, 89));
        commit("部队集结𠀀");
        press(SDL_SCANCODE_RETURN);
        Windows_Message_Handler();
        CHAT_CHECK(!entry && !Session.Messages.Is_Edit() && GetFocus() == MainWindow);
    }
    if (team_sent && Session.Type == GAME_IPX && Frame <= 175) {
        unsigned expected = 0;
        const auto teams = team_code();
        for (int i = 0; i < seats.count; ++i) {
            if (teamed(teams, seats.local, i)) expected |= 1u << i;
            for (const auto& row : shown)
                if (row.rfind(sender(i) + ":[Team] 部队集结𠀀", 0) == 0)
                    team_seen |= 1u << i;
        }
        // Keep checking after receipt too, in case a delayed packet
        // from an opponent arrives on a later frame.
        CHAT_CHECK(!(team_seen & ~expected));
        if (!team_checked && team_seen == expected) {
            team_checked = true;
            std::printf("ra2: team chat mask %u OK\n", team_seen);
            std::fflush(stdout);
        }
        CHAT_CHECK(team_checked || Frame < 165);
    }
    if (seats.count == 3 && seats.total() == 3) {
        if (!team_code()) return exercise_alliances(seats.local);
        if (team_at(team_code(), 0) < 0 && teamed(team_code(), 1, 2)) return exercise_beacons(seats.local);
    }
    return true;
}
} // namespace ra2::game
