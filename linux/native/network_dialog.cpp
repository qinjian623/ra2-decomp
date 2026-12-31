// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include "connection_port.h"
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include "always.h"
#include "input_events.h"
#include "msgloop.h"
#include "network_dialog.h"
#include "lan_names.h"
#include "file_picker.h"
#include "replay_dialog.h"
#include "pixels.h"
#include "../net/duel.h"

namespace OwnerDraw { int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM); }

namespace ra2::game {
namespace {
constexpr int players = 17193, computers = 17194, record = 17195, resume = 17196, sidebar = 17198;
constexpr int nickname_label = 17263;
constexpr int socket_number = 1489, room_name = 1491, role = 1492, room_label = 1490;
constexpr int kind = 17189, maps_list = 17190, selected_map = 17191, description = 17192;

void combo(HWND window, int id, std::initializer_list<const char*> choices, int selected, int count = -1)
{
    HWND box = GetDlgItem(window, id);
    SendMessageA(box, CB_RESETCONTENT, 0, 0);
    for (auto* label : choices) {
        if (count == 0) break;
        SendMessageA(box, CB_ADDSTRING, 0, LPARAM(label));
        --count;
    }
    SendMessageA(box, CB_SETITEMHEIGHT, WPARAM(-1), 23);
    SendMessageA(box, CB_SETITEMHEIGHT, 0, 20);
    SendMessageA(box, CB_SETCURSEL, selected, 0);
}
} // namespace

void NetworkDialog::background(pixels::Canvas canvas)
{
    using namespace pixels;
    canvas.box(42,43,48,4,cyan);
    canvas.label(42,64,"LAN GAME",paper,4);
    canvas.label(42,128,"GAME MODE",muted,1);
    canvas.label(328,128,"PLAY AS",muted,1);
    canvas.label(42,197,"UDP / COM1-4",muted,1);
    canvas.label(42,267,"BATTLEFIELD",muted,1);
    canvas.box(42,479,540,1,border);
    canvas.label(42,497,"SELECT THE SAME MAP AND PORT AS THE HOST",paper,1);
    const char* local = std::getenv("RA2_IPX_LOCAL");
    canvas.label(42,522,local && *local ? "UDP / CONFIGURED LAN PEERS" : "UDP / THIS COMPUTER ONLY",cyan,1);
    canvas.label(310,522,"COM1-4 / TWO PLAYERS BY CABLE",muted,1);
}

void NetworkDialog::select_map(HWND window)
{
    int index = SendDlgItemMessageA(window, maps_list, LB_GETCURSEL, 0, 0);
    if (index < 0) return;
    // The last, optional row is a preset. It never supplies a file path.
    const bool river = river_available() && std::size_t(index) == fields.size();
    if (!river && std::size_t(index) >= fields.size()) return;
    const bool changed = river != bases.river;
    bases.river = river;
    field = river ? std::string{} : fields[index].path;
    if (changed && mode == Mode::follow) {
        if (river) join_seat = std::clamp(int(SendDlgItemMessageA(window, role, CB_GETCURSEL, 0, 0)) + 2, 2, 8);
        refresh_roles(window);
    }
    const bool crossing = mode == Mode::bases && bases.can_use_strait(field);
    SetDlgItemTextA(window, selected_map, river ? "Alder Crossing" : !field.empty() ? field.c_str() :
                    crossing && bases.strait ? "Built-in strait" : "Built-in battlefield");
    SetDlgItemTextA(window, description, group() ? "Of these, computer players" :
                    crossing ? "Strait option in setup" :
                    mode == Mode::bases ? "Credits and visibility next" : "Each player commands one scout");
}

void NetworkDialog::remember(HWND window)
{
    char text[32]{};
    GetDlgItemTextA(window, nickname, text, sizeof(text));
    name = text;
    GetDlgItemTextA(window, socket_number, text, sizeof(text));
    (mode == Mode::duel ? duel_port : trial_port) = text;
    if (mode == Mode::duel) {
        GetDlgItemTextA(window, room_name, text, sizeof(text));
        match.room = text;
    }
    const int selected = SendDlgItemMessageA(window, role, CB_GETCURSEL, 0, 0);
    if (mode == Mode::follow) {
        if (!bases.river) join_seat = std::clamp(selected + 2, 2, 8);
        bases.engine_sidebar = SendDlgItemMessageA(window, sidebar, BM_GETCHECK, 0, 0) == BST_CHECKED;
    } else {
        match.guest = selected > 0;
        if (mode == Mode::bases) bases.seat = selected + 1;
    }
    if (mode == Mode::scouts || mode == Mode::follow)
        bases.record = SendDlgItemMessageA(window, record, BM_GETCHECK, 0, 0) == BST_CHECKED;
    select_map(window);
}

void NetworkDialog::refresh_roles(HWND window)
{
    const bool follow = mode == Mode::follow;
    const int roles = follow ? (bases.river ? 1 : 7) : group() ? bases.humans() : 2;
    if (follow)
        combo(window, role, {"Join / blue", "Join / green", "Join / yellow", "Join / orange",
                             "Join / pink", "Join / cyan", "Join / purple"}, bases.river ? 0 : join_seat - 2, roles);
    else if (mode == Mode::duel) combo(window, role, {"Host / vehicle", "Join / infantry"}, match.guest);
    else if (group())
        combo(window, role, {"Host / red", "Join / blue", "Join / green", "Join / yellow",
                             "Join / orange", "Join / pink", "Join / cyan", "Join / purple"},
              bases.seat - 1, bases.humans());
    else combo(window, role, {"Host / red", "Join / blue"}, match.guest);
    MoveWindow(GetDlgItem(window, role),328,147,254,27 + 20*roles,FALSE);
}

void NetworkDialog::refresh(HWND window)
{
    const bool duel = mode == Mode::duel;
    const bool base = mode == Mode::bases;
    const bool follow = mode == Mode::follow;
    // Append after the disk maps to preserve their indices. A file chosen
    // in Browse takes precedence when the network page reopens.
    HWND list = GetDlgItem(window, maps_list);
    const int count = int(fields.size());
    const bool listed = SendMessageA(list, LB_GETCOUNT, 0, 0) > count;
    if (river_available() && !listed)
        SendMessageA(list, LB_ADDSTRING, 0, LPARAM(i18n::translate("Alder Crossing")));
    else if (!river_available() && listed)
        SendMessageA(list, LB_DELETESTRING, count, 0);
    if (!river_available() || !field.empty()) bases.river = false;
    refresh_roles(window);
    ShowWindow(GetDlgItem(window, players), base ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window, resume), mode == Mode::scouts || follow ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window, record), mode == Mode::scouts || follow ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window, sidebar), follow ? SW_SHOW : SW_HIDE);
    SendDlgItemMessageA(window, sidebar, BM_SETCHECK, bases.engine_sidebar ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageA(window, record, BM_SETCHECK, bases.record ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(GetDlgItem(window, record), recording_available());
    ShowWindow(GetDlgItem(window, computers), group() ? SW_SHOW : SW_HIDE);
    if (group() && SendDlgItemMessageA(window, computers, CB_GETCOUNT, 0, 0) != bases.players - 1) {
        combo(window, computers, {"0", "1", "2", "3", "4", "5", "6"}, bases.computers, bases.players - 1);
        MoveWindow(GetDlgItem(window, computers),356,215,226,27+20*(bases.players-1),FALSE);
    } else if (group() && SendDlgItemMessageA(window, computers, CB_GETCURSEL, 0, 0) != bases.computers) {
        SendDlgItemMessageA(window, computers, CB_SETCURSEL, bases.computers, 0);
    }
    int selected = 0;
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (fields[i].path == field) selected = int(i);
    SendDlgItemMessageA(window, maps_list, LB_SETCURSEL, bases.river ? count : selected, 0);
    select_map(window);
    SetDlgItemTextA(window, socket_number, (duel ? duel_port : trial_port).c_str());
    SetDlgItemTextA(window, room_name, match.room.c_str());
    SetDlgItemTextA(window, nickname_label, duel ? "Name for LAN saves" : "Player name (optional)");
    ShowWindow(GetDlgItem(window, room_name), duel ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window, room_label), duel || base ? SW_SHOW : SW_HIDE);
    SetDlgItemTextA(window, room_label, duel ? "Room name" : "Total players");
    ShowWindow(GetDlgItem(window, description), duel || follow ? SW_HIDE : SW_SHOW);
    MoveWindow(GetDlgItem(window, room_label),193,193,duel ? 390 : 145,19,FALSE);
    MoveWindow(GetDlgItem(window, description),base ? 356 : 193,group() ? 193 : 211,
               base ? 245 : 258,group() ? 19 : 33,FALSE);
    SetDlgItemTextA(window, IDOK, base ? "Base setup" : follow ? "Get rules and join" : "Start");
}

bool NetworkDialog::accept(HWND window, bool loading)
{
    remember(window);
    const auto& text = mode == Mode::duel ? duel_port : trial_port;
    const bool direct = loading || (mode == Mode::bases && !group()) || mode == Mode::scouts;
    const unsigned port = parse_port(text, direct);
    if (!port) {
        SetDlgItemTextA(window, prompt, direct ? "Enter UDP port 1024-65535 or COM1-4" :
                                             "Choose a UDP port from 1024 to 65535");
        SetFocus(GetDlgItem(window, socket_number));
        SendDlgItemMessageA(window, socket_number, EM_SETSEL, 0, -1);
        return false;
    }
    if ((loading || mode != Mode::duel) && !name.empty() && !valid_player_name(name)) {
        SetDlgItemTextA(window, prompt, "Name: 1-19 UTF-8 bytes. No outer spaces or : , [ ]");
        SetFocus(GetDlgItem(window, nickname));
        SendDlgItemMessageA(window, nickname, EM_SETSEL, 0, -1);
        return false;
    }
    // The save supplies the role, map and player counts. The connection and
    // the optional display name are local to the new game.
    if (loading) {
        save_port = port;
        return true;
    }
    if (group()) {
        const char* local = std::getenv("RA2_IPX_LOCAL");
        const char* others = std::getenv("RA2_IPX_PEERS");
        const std::string_view list = others ? others : "";
        if (local && *local && (list.empty() || std::count(list.begin(), list.end(), ',') + 1 < bases.humans() - 1)) {
            SetDlgItemTextA(window, prompt, "Add every player's address under LAN addresses");
            SetFocus(GetDlgItem(window, address_button));
            return false;
        }
    }
    if (mode == Mode::duel) {
        if (!net::valid_room(match.room)) {
            SetDlgItemTextA(window, prompt, "Use 1 to 19 UTF-8 bytes. Avoid hidden characters");
            SetFocus(GetDlgItem(window, room_name));
            return false;
        }
        match.port = port;
    } else bases.port = int(port);
    return true;
}

INT_PTR CALLBACK NetworkDialog::process(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    if (auto rc = OwnerDraw::Default_Dialog_Proc(window, msg, w, l)) return rc;
    if (msg != WM_COMMAND) return FALSE;
    auto* result = reinterpret_cast<int*>(GetWindowLongA(window, DWL_USER));
    auto* d = reinterpret_cast<NetworkDialog*>(GetWindowLongPtrA(window, GWLP_USERDATA));
    if (!result || !d) return FALSE;
    const int id = LOWORD(w), notification = HIWORD(w);
    if ((id == kind || id == players) && notification == CBN_DROPDOWN)
        d->initial_river = d->bases.river;
    if (id == kind && (notification == CBN_SELCHANGE || notification == CBN_SELENDCANCEL)) {
        d->remember(window);
        d->mode = Mode(SendDlgItemMessageA(window, kind, CB_GETCURSEL, 0, 0));
        if (notification == CBN_SELENDCANCEL) d->bases.river = d->initial_river;
        d->refresh(window);
    } else if ((id == players || id == computers) && notification == CBN_DROPDOWN) {
        d->initial_seat = SendDlgItemMessageA(window, role, CB_GETCURSEL, 0, 0) + 1;
        d->initial_computers = d->bases.computers;
    } else if ((id == players || id == computers) && (notification == CBN_SELCHANGE || notification == CBN_SELENDCANCEL)) {
        d->remember(window);
        d->bases.players = 2 + SendDlgItemMessageA(window, players, CB_GETCURSEL, 0, 0);
        if (notification == CBN_SELENDCANCEL) {
            if (id == players) d->bases.river = d->initial_river;
            d->bases.seat = d->initial_seat;
            d->bases.computers = d->initial_computers;
        } else if (id == computers) {
            d->bases.computers = SendDlgItemMessageA(window, computers, CB_GETCURSEL, 0, 0);
        }
        d->bases.computers = std::clamp(d->bases.computers, 0, d->bases.players - 2);
        d->bases.seat = std::clamp(d->bases.seat, 1, d->bases.humans());
        d->match.guest = d->bases.seat != 1;
        d->refresh(window);
    } else if (id == maps_list && notification == LBN_SELCHANGE) {
        d->select_map(window);
    } else if (id == saves_button && notification == BN_CLICKED) {
        if (d->accept(window, true)) *result = saves;
        return TRUE;
    } else if (notification == BN_CLICKED && (id == address_button || id == browse_button || id == IDCANCEL)) {
        d->remember(window);
        *result = id == address_button ? addresses : id == browse_button ? browse : 18;
        return TRUE;
    } else if (notification == BN_CLICKED && (id == IDOK || (id == resume && (d->mode == Mode::scouts || d->mode == Mode::follow)))) {
        if (d->accept(window)) {
            d->bases.resume = id == resume;
            *result = start;
        }
        return TRUE;
    } else if (!((id == role && notification == CBN_SELCHANGE) ||
                 ((id == room_name || id == socket_number || id == nickname) && notification == EN_CHANGE))) return FALSE;
    SetDlgItemTextA(window, prompt, "");
    return TRUE;
}

// The IPX template lists the card selector after the edit fields, and
// only edits have WS_TABSTOP. Use the visible order on both Linux pages.
void NetworkDialog::tab_order(HWND window, std::initializer_list<int> ids)
{
    HWND previous = HWND_TOP;
    for (int id : ids) {
        HWND item = GetDlgItem(window, id);
        SetWindowLongA(item, GWL_STYLE, GetWindowLongA(item, GWL_STYLE) | WS_TABSTOP);
        SetWindowPos(item, previous, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        previous = item;
    }
}

bool NetworkDialog::populate(HWND window, Entries maps)
{
    for (auto item = GetWindow(window, GW_CHILD); item; item = GetWindow(item, GW_HWNDNEXT))
        ShowWindow(item, SW_HIDE);
    auto place = [&](int id, int x, int y, int w, int h, const char* label = nullptr) {
        auto item = GetDlgItem(window, id);
        if (!item || !MoveWindow(item, x, y, w, h, FALSE)) return false;
        if (label) SetWindowTextA(item, label);
        ShowWindow(item, SW_SHOW);
        return true;
    };
    auto add = [&](int id, const char* type, DWORD style, int x, int y, int w, int h, const char* label = "") {
        return CreateWindowExA(0, type, label, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                               window, HMENU(id), GetModuleHandleA(nullptr), nullptr);
    };
    // Use an independent line for errors. The original hover tips clear 1685.
    SetWindowLongA(GetDlgItem(window, 1685), GWL_ID, prompt);
    if (!place(1684,638,1,162,21,"LAN game") || !place(prompt,42,552,562,27,"") ||
        !place(IDOK,638,198,162,37) || !place(IDCANCEL,638,562,162,37,"Back") ||
        !place(role,328,147,254,67) || !place(socket_number,42,215,130,27) ||
        !place(room_label,193,193,390,19,"Room name") || !place(room_name,193,215,389,27) ||
        !add(nickname_label,"Static",SS_CENTERIMAGE,328,43,254,21) ||
        !add(nickname,"Edit",WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,328,68,254,27) ||
        !add(kind,"ComboBox",CBS_DROPDOWNLIST | CBS_HASSTRINGS,42,147,266,107) ||
        !add(players,"ComboBox",CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,193,215,145,167) ||
        !add(computers,"ComboBox",CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,356,215,226,167) ||
        !add(description,"Static",SS_CENTERIMAGE,193,211,258,33) ||
        !add(record,"Button",BS_AUTOCHECKBOX,454,215,128,24,"Record game") ||
        !add(sidebar,"Button",BS_AUTOCHECKBOX,193,215,235,24,"Game sidebar") ||
        !add(maps_list,"ListBox",LBS_NOTIFY | WS_VSCROLL,42,286,540,144) ||
        !add(selected_map,"Static",SS_CENTERIMAGE,42,437,540,26) ||
        !add(resume,"Button",BS_OWNERDRAW,638,286,162,37,"Resume F6 save") ||
        !add(browse_button,"Button",BS_OWNERDRAW,638,330,162,37,"Browse files") ||
        !add(saves_button,"Button",BS_OWNERDRAW,638,374,162,37,"LAN saves") ||
        !add(address_button,"Button",BS_OWNERDRAW,638,242,162,37,"LAN addresses")) return false;
    combo(window, kind, {"Base battle", "Scout battle", "Vehicle vs. infantry test", "Join with host rules"}, int(mode));
    combo(window, players, {"2 players", "3 players", "4 players", "5 players",
                            "6 players", "7 players", "8 players"}, bases.players - 2);
    HWND socket = GetDlgItem(window, socket_number);
    SetWindowLongA(socket, GWL_STYLE, GetWindowLongA(socket, GWL_STYLE) & ~ES_NUMBER);
    SendDlgItemMessageA(window, socket_number, EM_LIMITTEXT, 6, 0);
    // Retain at least one overflowing scalar, even if it takes four
    // bytes. A long pasted name must not silently join a shorter room.
    SendDlgItemMessageA(window, room_name, EM_LIMITTEXT, net::max_room_length + 4, 0);
    SendDlgItemMessageA(window, nickname, EM_LIMITTEXT, max_player_name_bytes + 4, 0);
    SetDlgItemTextA(window, nickname, name.c_str());
    // An absolute path selected on another page may be outside --game-dir.
    // Keep it selected when returning from the file picker or LAN settings.
    if (!field.empty() && std::none_of(maps.begin(), maps.end(), [&](const auto& item) {
            return item.path == field;
        })) {
        maps.insert(maps.begin(), {field, std::filesystem::path(field).filename().string()});
    }
    fields = std::move(maps);
    fields.insert(fields.begin(), {"", i18n::translate("Built-in battlefield")});
    auto box = GetDlgItem(window, maps_list);
    SendMessageA(box, LB_SETITEMHEIGHT, 0, 23);
    for (const auto& item : fields)
        if (SendMessageA(box, LB_ADDSTRING, 0, LPARAM(item.label.c_str())) < 0) return false;
    refresh(window);
    tab_order(window, {nickname, kind, role, socket_number, players, computers, room_name, sidebar, record,
                       maps_list, IDOK, address_button, resume, browse_button, saves_button, IDCANCEL});
    SetWindowLongPtrA(window, GWLP_USERDATA, LONG_PTR(this));
    SetFocus(GetDlgItem(window, kind));
    return true;
}

void NetworkDialog::append_name(std::vector<std::string>& args) const
{
    // Use one argument so a nickname starting with '-' cannot become an option.
    if (valid_player_name(name)) args.emplace_back("--player-name=" + name);
}

SetupResult NetworkDialog::prepare(std::vector<std::string>& args)
{
    if (mode == Mode::follow) {
        args = {"--join", "--use-host-rules", "--port", port_name(bases.port),
                "--seat", std::to_string(bases.river ? 2 : join_seat)};
        if (bases.river) args.emplace_back("--river");
        else if (!field.empty()) args.insert(args.end(), {"--battlefield", file_argument(field)});
        if (bases.engine_sidebar) args.emplace_back("--engine-sidebar");
        if (bases.resume) args.emplace_back("--resume");
        append_name(args);
        return add_recording(args, bases.record && !bases.resume) ? SetupResult::start : SetupResult::error;
    }
    const char* player = match.guest ? "--join" : "--host";
    if (mode == Mode::bases) {
        auto result = base_dialog(bases, field, player);
        if (result != SetupResult::start) return result;
        trial_port = port_name(bases.port);
        args = bases.arguments(field, player);
    } else if (mode == Mode::scouts) {
        args = {player, serial_port(bases.port) ? "--serial" : "--port", port_name(bases.port)};
        if (bases.resume) args.emplace_back("--resume");
        if (!field.empty()) args.insert(args.end(), {"--battlefield", file_argument(field)});
    } else return SetupResult::error;
    append_name(args);
    return add_recording(args, bases.record && !bases.resume) ? SetupResult::start : SetupResult::error;
}

bool NetworkDialog::exercise(HWND window, int button)
{
    auto* result = reinterpret_cast<int*>(GetWindowLongA(window, DWL_USER));
    if (!result || SendDlgItemMessageA(window, kind, CB_GETCOUNT, 0, 0) != 4 ||
        SendDlgItemMessageA(window, role, CB_GETCOUNT, 0, 0) != 2 ||
        SendDlgItemMessageA(window, maps_list, LB_GETCOUNT, 0, 0) < 1) return false;
    auto press = [&](int id, SDL_Scancode key) {
        SetFocus(GetDlgItem(window, id));
        if (!events::push_key(key)) return false;
        Windows_Message_Handler();
        return true;
    };
    auto invalid = [&](int id, const char* text, int action = IDOK) {
        SetDlgItemTextA(window, id, text);
        SendDlgItemMessageA(window, action, BM_CLICK, 0, 0);
        return *result == -1 && GetFocus() == GetDlgItem(window, id) && GetWindowTextLengthA(GetDlgItem(window, prompt));
    };
    if (button == saves_button) {
        if (!invalid(socket_number, "1023", button) || !invalid(socket_number, "65536", button) ||
            !invalid(socket_number, "COM5", button)) return false;
        SetDlgItemTextA(window, socket_number, save_port ? "com3" : "35123");
        if (!invalid(nickname, "房主:玩家", button)) return false;
        SetDlgItemTextA(window, nickname, save_port ? "" : "溪谷");
        return IsWindowVisible(GetDlgItem(window, saves_button));
    }
    if (button == browse_button)
        return IsWindowVisible(GetDlgItem(window, browse_button)) &&
               SendDlgItemMessageA(window, maps_list, LB_GETCURSEL, 0, 0) == 1 &&
               field == "/test/other.zip:river.yro:Lake.map";
    if (button == address_button) {
        // Cancelling an open drop-down restores the selection. Its
        // dependent controls and the pending launch must follow it.
        if (!press(kind, SDL_SCANCODE_F4) || !press(kind, SDL_SCANCODE_END) || mode != Mode::follow ||
            !IsWindowVisible(GetDlgItem(window, sidebar)) || !IsWindowVisible(GetDlgItem(window, record)) ||
            IsWindowVisible(GetDlgItem(window, players)) || !IsWindowVisible(GetDlgItem(window, resume)) ||
            !press(kind, SDL_SCANCODE_ESCAPE) || *result != -1) return false;
        if (!press(kind, SDL_SCANCODE_END) || !press(role, SDL_SCANCODE_END) ||
            !invalid(socket_number, "COM1")) return false;
        SetDlgItemTextA(window, socket_number, "35123");
        if (!invalid(nickname, " ") || !invalid(nickname, "先行者[1]") ||
            !invalid(nickname, "青山绿水长桥𠀀") || !invalid(nickname, "桥\u200b北")) return false;
        SetDlgItemTextA(window, nickname, "桥𠀀北青石站");
        SendDlgItemMessageA(window, sidebar, BM_CLICK, 0, 0);
        std::vector<std::string> follow, expected{"--join", "--use-host-rules", "--port", "35123",
                                                  "--seat", "8", "--engine-sidebar", "--player-name=桥𠀀北青石站"};
        if (!accept(window)) return false;
        // Saved local map and AI choices never override the host in Follow mode.
        const auto original = bases;
        bases.strait = true;
        if (prepare(follow) != SetupResult::start || follow != expected) return false;
        bases.players = 8;
        bases.computers = 6;
        bases.ai_levels[5] = 3;
        if (prepare(follow) != SetupResult::start || follow != expected) return false;
        // Following a river game only sends seat 2 and the local preset.
        // The old seat must return when selecting the ordinary field.
        if (!press(maps_list, SDL_SCANCODE_END) || !bases.river || !field.empty() ||
            SendDlgItemMessageA(window, role, CB_GETCOUNT, 0, 0) != 1 || !accept(window) ||
            prepare(follow) != SetupResult::start || follow != std::vector<std::string>{
                "--join","--use-host-rules","--port","35123","--seat","2","--river",
                "--engine-sidebar","--player-name=桥𠀀北青石站"} ||
            !press(maps_list, SDL_SCANCODE_HOME) || bases.river || !accept(window) ||
            prepare(follow) != SetupResult::start || follow != expected) return false;
        bases = original;
        bases.strait = true;
        auto field_title = [&](std::string_view title) {
            char text[64]{};
            return GetDlgItemTextA(window, selected_map, text, sizeof(text)) && title == text;
        };
        bases.ai_levels[5] = 3;
        SendDlgItemMessageA(window, sidebar, BM_CLICK, 0, 0);
        if (!press(kind, SDL_SCANCODE_HOME) || mode != Mode::bases || !field_title("Built-in strait") ||
            !press(maps_list, SDL_SCANCODE_END) || !bases.river || !field.empty() || !field_title("Alder Crossing") ||
            !press(players, SDL_SCANCODE_F4) || !press(players, SDL_SCANCODE_END) || bases.river ||
            !press(players, SDL_SCANCODE_ESCAPE) || !bases.river || !field_title("Alder Crossing") ||
            !press(players, SDL_SCANCODE_END) || bases.river || !field_title("Built-in battlefield") ||
            SendDlgItemMessageA(window, maps_list, LB_GETCOUNT, 0, 0) != int(fields.size()) ||
            !press(role, SDL_SCANCODE_END) ||
            SendDlgItemMessageA(window, role, CB_GETCOUNT, 0, 0) != 8 || !IsWindowEnabled(GetDlgItem(window, maps_list)) ||
            !press(players, SDL_SCANCODE_F4) || !press(players, SDL_SCANCODE_HOME) ||
            !press(players, SDL_SCANCODE_ESCAPE) || bases.players != 8 || bases.seat != 8 ||
            !press(computers, SDL_SCANCODE_F4) || !press(computers, SDL_SCANCODE_END) ||
            !press(computers, SDL_SCANCODE_ESCAPE) || bases.computers != 0 || bases.seat != 8 ||
            !press(computers, SDL_SCANCODE_END) || bases.computers != 6 || bases.seat != 2 || bases.ai_levels[5] != 3 ||
            SendDlgItemMessageA(window, role, CB_GETCOUNT, 0, 0) != 2 ||
            !press(players, SDL_SCANCODE_F4) || !press(players, SDL_SCANCODE_HOME) ||
            !press(players, SDL_SCANCODE_ESCAPE) || bases.computers != 6 || bases.players != 8 ||
            !press(computers, SDL_SCANCODE_HOME) || !press(role, SDL_SCANCODE_END) ||
            !press(players, SDL_SCANCODE_UP) || bases.players != 7 || bases.seat != 7 ||
            !press(players, SDL_SCANCODE_HOME) || !press(role, SDL_SCANCODE_HOME) ||
            !IsWindowEnabled(GetDlgItem(window, maps_list)) || bases.ai_levels[5] != 3) return false;
        bases.ai_levels = original.ai_levels;
        if (mode != Mode::bases || IsWindowVisible(GetDlgItem(window, room_name)) ||
            !press(kind, SDL_SCANCODE_DOWN) || mode != Mode::scouts || !field_title("Built-in battlefield") ||
            !press(role, SDL_SCANCODE_DOWN) || !invalid(socket_number, "65536") ||
            !invalid(socket_number, "065535") || !invalid(socket_number, "COM5") ||
            !invalid(socket_number, "1")) return false;
        SetDlgItemTextA(window, socket_number, "35123");
        if (fields.size() > 1 && (!press(maps_list, SDL_SCANCODE_DOWN) || field != fields[1].path)) return false;
        return true;
    }
    if (button == IDCANCEL)
        return mode == Mode::duel && match.room == "Match 1" && match.port == 35123 && match.guest;
    // The address page closes and reopens the dialog. Verify the actual
    // controls and the arguments that would be sent to the scout trial.
    if (mode != Mode::scouts || !match.guest || !accept(window) ||
        field != fields[fields.size() > 1 ? 1 : 0].path) return false;
    std::vector<std::string> args, expected{"--join", "--port", "35123"};
    if (!field.empty()) expected.insert(expected.end(), {"--battlefield", field});
    expected.emplace_back("--player-name=桥𠀀北青石站");
    if (prepare(args) != SetupResult::start || args != expected ||
        !press(kind, SDL_SCANCODE_DOWN) || mode != Mode::duel ||
        !IsWindowVisible(GetDlgItem(window, room_name))) return false;
    HWND item = GetDlgItem(window, kind);
    for (int id : {role, socket_number, room_name, maps_list, IDOK, address_button, browse_button, saves_button, IDCANCEL, nickname, kind}) {
        item = GetNextDlgTabItem(window, item, FALSE);
        if (item != GetDlgItem(window, id)) return false;
    }
    if (!invalid(room_name, "") || !invalid(room_name, "霜\u200b桥")) return false;
    SetDlgItemTextA(window, socket_number, "35123");
    constexpr char room[] = " 红队𠀀 蓝队a";
    static_assert(sizeof(room) == net::max_room_length + 1);
    SetDlgItemTextA(window, room_name, room);
    if (!accept(window) || match.room != room) return false;
    // Exercise the real Edit limit. A second four-byte character must
    // trigger an error, not silently leave a valid nineteen-byte name.
    HWND edit = GetDlgItem(window, room_name);
    SetFocus(edit);
    SendMessageA(edit, EM_SETSEL, sizeof(room) - 1, -1);
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.text = "𠀀";
    if (!SDL_PushEvent(&text)) return false;
    Windows_Message_Handler();
    SendDlgItemMessageA(window, IDOK, BM_CLICK, 0, 0);
    if (*result != -1 || GetFocus() != edit || match.room != std::string(room) + "𠀀" ||
        !GetWindowTextLengthA(GetDlgItem(window, prompt))) return false;
    SetDlgItemTextA(window, room_name, "Match 1");
    return true;
}
} // namespace ra2::game
