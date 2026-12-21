// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_chat.h"
#include "lan_diplomacy.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstring>
#include "window.h"
#include "../font/localization.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_rect.h"
#include "keyboard.h"
#include "_map.h"
#include "_tactica.h"
#include "tactical.h"
#include "house.h"
#include "beacon.h"
#include "mainloop.h"
#include "session.h"
#include "txtlabel.h"

extern BeaconManagerClass BeaconManager;
extern bool NativeBeaconLabels;

namespace ra2::game {
namespace {
// The engine reserves 98 UTF-16 units, including the space appended
// by MessageListClass::Input on Enter and the trailing zero.
constexpr int limit = 96, row_width = 608;
constexpr wchar_t team_prefix[] = L"[Team] ";
constexpr int prefix_units = sizeof(team_prefix) / sizeof(wchar_t) - 1;
HWND field(int y, int height, bool readonly)
{
    // Chat history is click-through. Only the actual editor takes focus.
    return CreateWindowExA(readonly ? WS_EX_TRANSPARENT : 0, "Edit", "",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | (readonly ? ES_READONLY : 0),
        8, y, row_width, height, MainWindow, nullptr, nullptr, nullptr);
}

void destroy(HWND& h)
{
    if (h && IsWindow(h)) DestroyWindow(h);
    h = nullptr;
}

std::string utf8(const wchar_t* line)
{
    char text[(MAX_MESSAGE_LENGTH + 50)*4]{};
    if (!WideCharToMultiByte(CP_UTF8, 0, line, -1, text, sizeof(text), nullptr, nullptr)) return {};
    return text;
}

int selected_beacon()
{
    if (Session.Type != GAME_IPX || !PlayerPtr || !BeaconManager.AllocatedCount) return -1;
    const int owner = PlayerPtr->HeapID;
    if (owner >= 0 && owner < 8) {
        for (int i = 0; i < 3; ++i) {
            const auto* pin = BeaconManager.Beacons[owner][i];
            if (pin && pin->IsFlashing && pin->VisibleToPlayer()) return i;
        }
    }
    return -1;
}

std::vector<std::string> wrap(const std::vector<std::string>& messages)
{
    std::vector<std::string> result;
    for (const auto& message : messages) {
        std::string line;
        for (auto p = message.c_str(); *p;) {
            auto first = p;
            if (!SDL_StepUTF8(&p, nullptr)) break;
            const auto size = line.size();
            line.append(first, p);
            const int pixels = i18n::measure_control(line);
            if ((pixels > 0 ? pixels : int(SDL_utf8strlen(line.c_str())) * 8) > row_width - 10) {
                line.resize(size);
                result.push_back(std::move(line));
                line.assign(first, p);
            }
        }
        if (!line.empty()) result.push_back(std::move(line));
    }
    return result;
}
} // namespace

LanChat::LanChat(const std::array<std::string, 8>* names)
{
    if (names) display_names = *names;
    NativeBeaconLabels = Session.Type == GAME_IPX;
    // Scenario initialization reserves six lines. Keep a simultaneous
    // greeting from every player, even in a full match.
    if (Session.NumPlayers > 6)
        Session.Messages.Init(TacticalRect.X + 3, TacticalRect.Y, int(rows.size()),
                              98, 14, -1, -1, 0, 20, 98, TacticalRect.Width - 6);
}

LanChat::~LanChat()
{
    finish(false);
    for (auto& row : rows) destroy(row);
    for (auto& group : captions)
        for (auto& label : group) destroy(label.window);
    NativeBeaconLabels = false;
}

const char* LanChat::hint()
{
    return Session.Type == GAME_IPX ? "ENTER CHAT  CTRL TEAM" : "ENTER CHAT";
}

const char* LanChat::beacon_hint()
{
    if (Session.Type != GAME_IPX) return "LIVE / NO PAUSE";
    if (Map.PlaceBeaconMode) return "CLICK TO PLACE BEACON";
    if (selected_beacon() >= 0) return "ENTER EDIT  DEL REMOVE";
    return LanDiplomacy::hint();
}

void LanChat::begin(bool allies)
{
    if (entry || Session.Messages.Is_Edit()) return;
    entry = field(562, 24, false);
    if (!entry) return;
    allies_only = allies;
    if (allies) BeaconManager.ClearSelection();
    editing_beacon = selected_beacon();
    const bool marking = editing_beacon >= 0;
    window::set_edit_units(entry, marking ? 24 : limit - (allies ? prefix_units : 0));
    if (marking) {
        const auto* pin = BeaconManager.Beacons[PlayerPtr->HeapID][editing_beacon];
        SetWindowTextA(entry, utf8(pin->Text).c_str());
        SendMessageA(entry, EM_SETSEL, 0, -1);
    }
    prompt = field(542, 20, true);
    if (prompt) SetWindowTextA(prompt, i18n::translate(marking ? "BEACON   ENTER SAVE   ESC CANCEL" :
        allies ? "ALLIES   ENTER SEND   ESC CANCEL" : "ENTER SEND   ESC CANCEL"));
    SetFocus(entry);
}

void LanChat::finish(bool send)
{
    if (!entry) return;
    char text[limit*4+1]{};
    if (send) GetWindowTextA(entry, text, sizeof(text));
    if (GetFocus() == entry) SetFocus(MainWindow);
    destroy(entry);
    destroy(prompt);
    const int pin = editing_beacon;
    editing_beacon = -1;
    if (!send || Session.Messages.Is_Edit()) return;
    if (pin < 0 && !text[std::strspn(text, " \r\n\t")]) return;

    wchar_t wide[limit+1]{};
    const int offset = allies_only ? prefix_units : 0;
    if (allies_only) std::memcpy(wide, team_prefix, sizeof(team_prefix));
    int count = MultiByteToWideChar(CP_UTF8, 0, text, -1, wide + offset, limit + 1 - offset);
    if (pin >= 0) {
        // The beacon may disappear during editing. In that case the
        // private annotation must never turn into a public chat line.
        if (count && selected_beacon() == pin) {
            BeaconManager.EditBeaconMessage(wide, -1, -1, true);
            BeaconManager.ClearSelection();
            Map.Flag_To_Redraw();
        }
        return;
    }
    if (count <= 1) return;
    // Let the normal chat handler select recipients and construct the
    // NET_MESSAGE. The native Edit has already committed the IME string.
    // The engine uses Home for allies. The trial uses physical Home
    // for the camera, so Ctrl+Enter selects this channel in the UI.
    KeyNumType key = allies_only ? KN_HOME : KN_RETURN;
    Message_Input(key);
    if (!Session.Messages.Is_Edit()) return;
    std::memcpy(Session.Messages.Get_Edit_Buf(), wide, (offset + count)*sizeof(wchar_t));
    key = KN_RETURN;
    Message_Input(key);
}

bool LanChat::receive(const MSG& msg)
{
    if (entry) {
        if (msg.hwnd == entry && msg.message == WM_KEYDOWN &&
            (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
            if (!(msg.lParam & (1u << 30)) && !window::composing(entry))
                finish(msg.wParam == VK_RETURN);
            return true;
        }
        if (msg.hwnd == MainWindow && (msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN))
            finish(false);
    } else if (msg.hwnd == MainWindow && msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN &&
               GetKeyState(VK_MENU) >= 0 && GetKeyState(VK_SHIFT) >= 0 &&
               !Session.Messages.Is_Edit()) {
        const bool allies = GetKeyState(VK_CONTROL) < 0;
        // A serial cable always reaches its only peer, even if hostile.
        if (!(msg.lParam & (1u << 30)) && (!allies || Session.Type == GAME_IPX)) begin(allies);
        return true;
    }
    return false;
}

void LanChat::refresh_beacons()
{
    if (!NativeBeaconLabels) return;
    for (int owner = 0; owner < 8; ++owner) {
        // Do not redisplay stale pins if the same players ally again later.
        if (BeaconManager.AllocatedCount && PlayerPtr && owner < Houses.Count() && Houses[owner] &&
            !allied_with_player(Houses[owner]))
            BeaconManager.DeleteAllBeacons(owner);
        for (int i = 0; i < 3; ++i) {
            auto& label = captions[owner][i];
            auto* pin = BeaconManager.Beacons[owner][i];
            Point2D p;
            if (!pin || !pin->Text[0] || !pin->VisibleToPlayer() || !TacticalMap ||
                !TacticalMap->Coord_To_Pixel(pin->BeaconCoord, p)) {
                destroy(label.window);
                continue;
            }
            const std::string text = utf8(pin->Text);
            const bool changed = !label.window || label.text != text;
            if (!label.window) label.window = field(0, 20, true);
            if (!label.window) continue;
            if (changed) {
                label.text = text;
                const int w = i18n::measure_control(text);
                label.width = std::min(TacticalRect.Width, 12 + (w > 0 ? w : int(SDL_utf8strlen(text.c_str())) * 12));
                SetWindowTextA(label.window, text.c_str());
            }
            const int x = TacticalRect.X + std::clamp(p.X - label.width/2, 0, TacticalRect.Width - label.width);
            const int y = TacticalRect.Y + std::max(0, p.Y - 48);
            if (changed || x != label.x || y != label.y) {
                label.x = x;
                label.y = y;
                MoveWindow(label.window, x, y, label.width, 20, TRUE);
            }
        }
    }
}

void LanChat::refresh()
{
    refresh_beacons();
    // System notices such as a changed game speed have id zero even
    // if the original host has left. Walk the queue in display order.
    TextLabelClass* label = Session.Messages.Get_Label(0);
    for (int slot = 0; !label && slot < Session.Players.Count(); ++slot) {
        auto* sender = Session.Players[slot];
        if (sender) label = Session.Messages.Get_Label(sender->Get_Color());
    }
    while (label && label->Get_Prev()) label = static_cast<TextLabelClass*>(label->Get_Prev());
    std::vector<std::string> history;
    for (; label; label = static_cast<TextLabelClass*>(label->Get_Next())) {
        if (!label->Text) continue;
        auto line = utf8(label->Text);
        bool player_line = false;
        for (int slot = 0; slot < Session.Players.Count(); ++slot) {
            auto sender = Session.Players[slot];
            if (!sender || int(label->UserData2) != sender->Get_Color()) continue;
            const auto tag = utf8(sender->Name);
            if (tag.empty() || line.rfind(tag + ":", 0) != 0) continue;
            player_line = true;
            // Players[0] is always local. The house ID is the same seat on every peer.
            const int seat = sender->Player.ID;
            if (unsigned(seat) < display_names.size() && !display_names[seat].empty())
                line.replace(0, tag.size(), "[" + std::to_string(seat + 1) + "] " + display_names[seat]);
            break;
        }
        if (!player_line && int(label->UserData2) != 0) continue;
        // The generated bitmap font does not cover Chinese. Draw chat and
        // system notices with the same Unicode control used for saves.
        label->SkipDraw = true;
        if (!player_line && !history.empty() && history.back() == line) continue;
        history.push_back(std::move(line));
    }
    if (history == shown) return;
    shown = std::move(history);
    auto lines = wrap(shown);
    if (lines.size() > rows.size()) lines.erase(lines.begin(), lines.end()-rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        auto& h = rows[i];
        if (i >= lines.size()) { destroy(h); continue; }
        if (!h) h = field(TacticalRect.Y + int(19*i), 19, true);
        if (h) SetWindowTextA(h, lines[i].c_str());
    }
}

bool LanChat::update(bool testing, bool host)
{
    refresh();
#ifdef RA2_TEST_CHAT
    if (testing && !exercise(host)) {
        std::fprintf(stderr, "ra2: chat failed at frame %d\n", int(Frame));
        return false;
    }
#endif
    return true;
}
} // namespace ra2::game
