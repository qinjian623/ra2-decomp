// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_diplomacy.h"
#include "lan_lobby.h"
#include "pixels.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_rect.h"
#include "_rules.h"
#include "rules.h"
#include "house.h"
#include "scenario.h"
#include "session.h"

void __fastcall Request_Alliance(int house);

namespace ra2::game {
namespace {
constexpr int top = 60, spacing = 53, height = 47;
constexpr unsigned colors[] = {0xf88879, 0x77b5fa, 0x6fd68b, 0xf2d476,
                               0xffae61, 0xff9dc9, 0x55def2, 0xc995fc};
bool selectable(int i)
{
    auto* house = Houses[i];
    return house && house != PlayerPtr && !house->IsDefeated && house->Is_Human_Player() &&
        (PlayerPtr->Is_Ally(house) || PlayerPtr->Is_Allowed_To_Ally(house));
}

int button(int x, int y, int count)
{
    if (x < 8 || x >= 160) return -1;
    if (y >= 542 && y < 580) return 8;
    if (y < top || y >= top + spacing*count || (y-top)%spacing >= height) return -1;
    return (y-top)/spacing;
}
} // namespace

bool allied_with_player(const HouseClass* house)
{
    return PlayerPtr && house && PlayerPtr->Is_Ally(house) && house->Is_Ally(PlayerPtr);
}

bool LanDiplomacy::enabled()
{
    return Session.Type == GAME_IPX && LanLobby::get() && LanLobby::get()->seats.total() > 2 &&
           Scen && !Scen->Special.IsAllianceFixed && Rule && Rule->AlliesAllowed && Rule->AllyChangeAllowed &&
           PlayerPtr && !PlayerPtr->IsDefeated;
}

const char* LanDiplomacy::hint()
{
    if (!enabled()) return "B BEACON / NO PAUSE";
    for (int i = 0; i < LanLobby::get()->seats.count; ++i) {
        auto* other = Houses[i];
        if (other && !other->IsDefeated && other->Is_Ally(PlayerPtr) && !PlayerPtr->Is_Ally(other))
            return "B BEACON  F3 REQUEST";
    }
    return "B BEACON  F3 ALLIES";
}

void LanDiplomacy::choose(int i)
{
    if (i >= 0 && i < LanLobby::get()->seats.count && pending[i] <= Frame && selectable(i)) {
        // Wait for the shared order queue before allowing another toggle.
        Request_Alliance(i);
        pending[i] = Frame + 18;
    }
}

bool LanDiplomacy::receive(const MSG& msg)
{
    if (msg.hwnd != MainWindow || !enabled()) return false;
    if (msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) {
        // Only plain F3 and number keys belong to the alliance panel. Read
        // this message's modifiers even when SDL queued the whole chord.
        if (msg.wParam != VK_ESCAPE && (GetKeyState(VK_CONTROL) < 0 ||
            GetKeyState(VK_SHIFT) < 0 || GetKeyState(VK_MENU) < 0)) return false;
        const bool down = msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30));
        if (msg.wParam == VK_F3 || (open && msg.wParam == VK_ESCAPE)) {
            if (down) {
                open = !open;
                pressed = -1;
            }
            return true;
        }
        if (open && msg.wParam >= '1' && msg.wParam <= '8') {
            if (down) choose(msg.wParam - '1');
            return true;
        }
    }
    if (!open || msg.message < WM_MOUSEMOVE || msg.message > WM_MOUSEWHEEL) return false;
    const int x = short(LOWORD(msg.lParam)) - (VisibleRect.Width - 168);
    const int y = short(HIWORD(msg.lParam));
    if (x < 0 && pressed < 0) return false;
    const int target = button(x, y, LanLobby::get()->seats.total());
    if (msg.message == WM_LBUTTONDOWN) pressed = target;
    if (msg.message == WM_LBUTTONUP) {
        if (pressed == target && target >= 0) {
            if (target == 8) open = false;
            else choose(target);
        }
        pressed = -1;
    }
    return msg.message != WM_MOUSEMOVE;
}

bool LanDiplomacy::draw(pixels::Canvas c)
{
    if (!open || !enabled()) return false;
    using namespace pixels;
    const auto& seats = LanLobby::get()->seats;
    c.box(0, 0, c.width, c.height, dark);
    c.label(12, 12, "ALLIANCES", paper);
    c.label(12, 38, "SELECT A PLAYER", muted, 1);
    for (int i = 0; i < seats.total(); ++i) {
        auto* other = Houses[i];
        const bool own = other == PlayerPtr;
        const bool out = !other || other->IsDefeated;
        const bool ai = i >= seats.count;
        const bool sent = !out && PlayerPtr->Is_Ally(other);
        const bool received = !out && other->Is_Ally(PlayerPtr);
        const bool waiting = !own && !out && pending[i] > Frame;
        const bool active = !waiting && !ai && selectable(i);
        const int y = top + i*spacing;
        c.box(8, y, 152, height, active ? (pressed == i ? border : rgb(0x1c3947)) : rgb(0x132630));
        c.box(8, y, 3, height, rgb(colors[i]));
        const char number[] = {char('1'+i), 0};
        c.label(17, y+7, number, paper, 1);
        c.label(33, y+7, seats.name(i), rgb(colors[i]), 1);
        if (ai) c.label(119, y+7, "AI", muted, 1);
        const char* label = out ? "ELIMINATED" : own ? "YOU" :
            waiting ? "SENDING ORDER" : ai ? (sent && received ? "ALLY" : "OPPONENT") :
            sent ? (received ? "ALLY / BREAK OFF" : "CANCEL REQUEST") :
            !active ? "LAST OPPONENT" : received ? "ACCEPT ALLIANCE" : "OFFER ALLIANCE";
        c.label(17, y+26, label, active ? (received ? amber : cyan) : muted, 1);
    }
    c.label(12, 492, "BOTH MUST AGREE", paper, 1);
    c.label(12, 516, "LIVE / NO PAUSE", amber, 1);
    c.box(8, 542, 152, 38, pressed == 8 ? border : rgb(0x1c3947));
    c.label(17, 555, "F3 CLOSE ALLIANCES", paper, 1);
    return true;
}
} // namespace ra2::game
