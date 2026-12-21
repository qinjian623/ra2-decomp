// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_speed.h"
#include "always.h"
#include "globals.h"
#include "goptions.h"
#include "house.h"
#include "session.h"
#include "event.h"
#include "queue.h"
#include "input_events.h"
#include <algorithm>
#include <cstdio>

namespace ra2::game {
namespace {
// Keep the original zero setting for existing matches and recordings.
// The generated LAN scenarios run at 15 ticks/s until the first change.
int level()
{
    return Options.GameSpeed == 0 ? 4 : std::clamp(Options.GameSpeed, 1, 6);
}
}

int LanSpeed::limit()
{
    constexpr int rates[] = {0, 45, 30, 20, 15, 12, 10};
    return rates[level()];
}

bool LanSpeed::receive(const MSG& msg)
{
    if (msg.message != WM_KEYDOWN && msg.message != WM_KEYUP) return false;
    const int change = adjustment(int(msg.wParam), GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_MENU) < 0);
    if (!change) return false;
    if (msg.message == WM_KEYUP || (msg.lParam & (1u << 30))) return true;
    if (!PlayerPtr || !GameActive || Session.Play) return true;
    if (!Session.Am_I_Master()) {
        notice = "HOST CONTROLS SPEED";
        return true;
    }
    // Post the same order as the original options dialog. Assigning
    // Options.GameSpeed here would change animation timing on just one peer.
    if (pending) return true;
    const int desired = std::clamp(level() + change, 1, 6);
    if (desired == level()) notice = "SPEED LIMIT";
    else if (OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::GAMESPEED, desired))) {
        pending = desired;
        notice = "CHANGING SPEED";
    }
    return true;
}

const char* LanSpeed::update()
{
    if (last != level()) {
        last = level();
        if (pending == last) pending = 0;
        std::snprintf(label, sizeof(label), "%s   %d FPS", Session.Am_I_Master() ? "+/-" : "LAN", limit());
        notice = label;
    }
    auto result = notice;
    notice = nullptr;
    return result;
}

bool LanSpeed::exercise(bool host)
{
    // The guest tries to speed up before the master sends any orders.
    if (Frame == 30 && !host) return events::push_key(SDL_SCANCODE_EQUALS);
    if (Frame == 62 && (level() != 4 || limit() != 15)) return false;
    if (Frame == 65 && host) return events::push_key(SDL_SCANCODE_MINUS);
    if (Frame == 98 && (level() != 5 || limit() != 12)) return false;
    if (Frame == 100 && host) return events::push_key(SDL_SCANCODE_KP_PLUS);
    if (Frame == 133 && (level() != 4 || limit() != 15)) return false;
    if (Frame == 155 && host)
        return events::push_group(SDL_SCANCODE_EQUALS, SDL_SCANCODE_LSHIFT, SDL_KMOD_LSHIFT);
    if (Frame == 195) {
        if (level() != 3 || limit() != 20) return false;
        std::puts("ra2: host speed changes 15 12 15 20 OK");
    }
    return true;
}
} // namespace ra2::game
