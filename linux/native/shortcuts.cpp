// SPDX-License-Identifier: GPL-3.0-or-later
#include "shortcuts.h"
#include "lan_speed.h"
#include "window.h"
#include <commctrl.h>
#include <cstdlib>
#include <cstring>
#include "input_events.h"
#include "always.h"
#include "command.h"
#include "keyboard.h"
#include "ccfile.h"
#include "_command.h"
#include "index.h"
#include "vector.h"
#include "msgloop.h"

void Init_Commands();
int __fastcall Hotkey_To_Key(int hotkey);
INT_PTR CALLBACK Hotkey_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);

namespace ra2::game {
namespace {
constexpr int commands = 1224, category = 1223, shortcut = 1229;
constexpr int assign = 1231, reset = 1232, apply = 1670;
bool reserved(int key) { return key == VK_ESCAPE || key == VK_DELETE || key == VK_SPACE; }

// Keep the same basic controls in the Linux menu and in generated missions.
// A mission may also supply production, beacon and team bindings.
Bindings trial_keys(Bindings keys)
{
    static const Bindings common{
        {'S', "StopObject"}, {'G', "GuardObject"}, {'X', "ScatterObject"},
        // Plain D deploys a base vehicle even when it isn't selected.
        {'D' | KN_CTRL_BIT, "DeployObject"},
        {'Q', "PlanningMode"}, {'N', "NextObject"}, {'N' | KN_SHIFT_BIT, "PreviousObject"},
        {'T', "TypeSelect"}, {'U', "HealthNav"}, {'Y', "VeterancyNav"},
        {'Z', "CenterView"}, {'F' | KN_CTRL_BIT, "Follow"}, {VK_F11, "ScreenCapture"}
    };
    for (const auto& [key, command] : common) {
        if (keys.count(key)) continue;
        bool assigned = false;
        for (const auto& entry : keys) {
            if (entry.second == command) {
                assigned = true;
                break;
            }
        }
        if (!assigned) keys.emplace(key, command);
    }
    return keys;
}

} // namespace

bool TrialShortcuts::screen_capture_key(WPARAM key)
{
    if (GetKeyState(VK_CONTROL) < 0) key |= KN_CTRL_BIT;
    if (GetKeyState(VK_SHIFT) < 0) key |= KN_SHIFT_BIT;
    if (GetKeyState(VK_MENU) < 0) key |= KN_ALT_BIT;
    if (conflict(key) || !HotkeyCommands.Is_Present(key)) return false;
    const auto* command = HotkeyCommands[key];
    return command && !std::strcmp(command->Get_Unique_Name(), "ScreenCapture");
}

const char* TrialShortcuts::conflict(int key)
{
    if (key >= VK_F5 && key <= VK_F10) return "Trial save or load key";
    if (key == 'R') return "R restarts the trial";
    if (key == VK_F12) return "F12 exits the trial";
    if (key == 'M') return "Minimap key";
    if (!active) return nullptr;
    if (active->network && LanSpeed::adjustment(key & 0xff, key & KN_CTRL_BIT, key & KN_ALT_BIT))
        return "Network game speed key";
    if (active->diplomacy && key == VK_F3) return "Alliance panel key";
    if (active->briefing && key == VK_F1) return "Mission briefing key";
    if (active->base_battle && key == VK_F4 && std::getenv("RA2_TRIAL_HARBOR")) return "Coast shortcut";
    if ((!active->production || active->base_battle) && (key == VK_HOME || key == VK_END || key == VK_TAB))
        return "Camera key";
    if (active->base_battle && (key == 'A' || key == 'D')) return "Base command key";
    const int number = order_number(key);
    if (active->shields && key == 'F') return "Building shield key";
    if (active->production && ((number && number <= active->order_count) || key == 'P' || key == 'C' || key == 'H'))
        return "Production key";
    return nullptr;
}

namespace {
INT_PTR key_message(HWND dialog, UINT message, WPARAM w, LPARAM l)
{
    const auto id = LOWORD(w);
    if (message != WM_COMMAND || (id != assign && id != shortcut && id != commands && id != category))
        return Hotkey_Dialog_Proc(dialog, message, w, l);
    constexpr int warning = 1597;
    int key = Hotkey_To_Key(SendDlgItemMessageA(dialog, shortcut, HKM_GETHOTKEY, 0, 0));
    const char* note = TrialShortcuts::conflict(key);
    auto row = SendDlgItemMessageA(dialog, commands, LB_GETCURSEL, 0, 0);
    auto cmd = row == LB_ERR ? 0 : SendDlgItemMessageA(dialog, commands, LB_GETITEMDATA, row, 0);
    auto bound = [=](int code) {
        return cmd && HotkeyCommands.Is_Present(code) && cmd == LPARAM(HotkeyCommands[code]);
    };
    if (reserved(key) || bound(VK_ESCAPE) || bound(VK_DELETE) || bound(VK_SPACE))
        note = "Reserved shortcut";
    if (id == assign && note) {
        SetDlgItemTextA(dialog, warning, note);
        return TRUE;
    }
    auto result = Hotkey_Dialog_Proc(dialog, message, w, l);
    if (id == shortcut && HIWORD(w) == EN_CHANGE) {
        if (!note && !key) note = "Assign to clear shortcut";
        if (!note && HotkeyCommands.Is_Present(key) && !bound(key)) note = "Replaces assigned command";
        SetDlgItemTextA(dialog, warning, note ? note : "");
    } else if (id == commands || id == category || (id == assign && (!key || bound(key)))) {
        // A binding saved in the main menu can conflict with this trial.
        note = nullptr;
        if (id == commands && cmd) {
            for (int i = 0; i < HotkeyCommands.Count(); ++i) {
                if (cmd == LPARAM(HotkeyCommands.Fetch_By_Position(i))) {
                    note = TrialShortcuts::conflict(HotkeyCommands.Fetch_ID_By_Position(i));
                    break;
                }
            }
        }
        SetDlgItemTextA(dialog, warning, note ? note : "");
    }
    return result;
}
} // namespace

void Shortcuts::restore(const Bindings& keys)
{
    HotkeyCommands.Clear();
    for (const auto& [key, name] : keys) {
        for (int i = 0; i < AllCommands.Count(); ++i) {
            auto cmd = AllCommands[i];
            if (name == cmd->Get_Unique_Name()) {
                HotkeyCommands.Add_Index(key, cmd);
                break;
            }
        }
    }
}

Bindings Shortcuts::capture()
{
    Bindings keys;
    for (int i = 0; i < HotkeyCommands.Count(); ++i) {
        const auto cmd = HotkeyCommands.Fetch_By_Position(i);
        if (cmd) keys[HotkeyCommands.Fetch_ID_By_Position(i)] = cmd->Get_Unique_Name();
    }
    return keys;
}

Shortcuts::Shortcuts(const Bindings& saved)
{
    Init_Commands();
    defaults = capture();
    if (!CCFileClass("KeyboardMD.ini").Is_Available(0)) defaults = trial_keys(std::move(defaults));
    opened = saved.empty() ? defaults : saved;
    for (const auto& [key, name] : defaults)
        if (reserved(key)) opened[key] = name;
    restore(opened);
}

Bindings Shortcuts::merge(Bindings keys, const Bindings& overrides)
{
    // A trial and a game installation can have different defaults. Keep
    // untouched commands and the three keys reserved by Init_Commands.
    for (const auto& [key, command] : overrides) {
        if (reserved(key)) continue;
        for (auto i = keys.begin(); i != keys.end();) {
            if (i->second == command && !reserved(i->first)) i = keys.erase(i);
            else ++i;
        }
        keys[key] = command;
    }
    return keys;
}

std::string Shortcuts::key_name(const Bindings& keys, const char* name)
{
    for (const auto& [code, command] : keys) {
        if (command != name || TrialShortcuts::conflict(code)) continue;
        std::string label;
        if (code & KN_CTRL_BIT) label += "Ctrl+";
        if (code & KN_ALT_BIT) label += "Alt+";
        if (code & KN_SHIFT_BIT) label += "Shift+";
        char key[32]{};
        if (GetKeyNameTextA(MapVirtualKeyA(code & 255, MAPVK_VK_TO_VSC) << 16, key, sizeof(key)))
            return label + key;
    }
    return "-";
}

Shortcuts::~Shortcuts()
{
    HotkeyCommands.Clear();
    for (int i = 0; i < AllCommands.Count(); ++i) delete AllCommands[i];
    AllCommands.Clear();
}

INT_PTR CALLBACK Shortcuts::process(HWND window, UINT message, WPARAM w, LPARAM l)
{
    // The retail dialog saves to, and on reset deletes, KeyboardMD.ini.
    // Keep changes for this session and leave the installation untouched.
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
        auto keys = reinterpret_cast<Shortcuts*>(GetWindowLongPtrA(window, GWLP_USERDATA));
        switch (LOWORD(w)) {
        case apply: case IDCANCEL:
            if (keys) {
                keys->applied = LOWORD(w) == apply;
                if (!keys->applied) restore(keys->opened);
            }
            if (auto result = reinterpret_cast<int*>(GetWindowLongPtrA(window, DWLP_USER))) *result = 18;
            return TRUE;
        case reset:
            if (keys) restore(keys->defaults);
            SetDlgItemTextA(window, 1597, "");
            SendMessageA(window, 0x467, 0, 0);
            return TRUE;
        }
    }
    return key_message(window, message, w, l);
}

TrialShortcuts* TrialShortcuts::active = nullptr;

TrialShortcuts::TrialShortcuts(bool factory, bool base, int orders, bool cover, bool brief) :
    defaults(trial_keys(Shortcuts::capture())), production(factory), base_battle(base), shields(cover),
    briefing(brief), order_count(orders), outer(active),
    previous(window::set_shortcut_dialog(process))
{
    Shortcuts::restore(defaults);
    active = this;
}

TrialShortcuts::~TrialShortcuts()
{
    window::set_shortcut_dialog(previous);
    active = outer;
}

INT_PTR CALLBACK TrialShortcuts::process(HWND dialog, UINT message, WPARAM w, LPARAM l)
{
    auto& trial = *active;
    if (message == WM_INITDIALOG) trial.opened = Shortcuts::capture();
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
        switch (LOWORD(w)) {
        case apply: case IDCANCEL:
            if (LOWORD(w) == IDCANCEL) Shortcuts::restore(trial.opened);
            if (auto result = reinterpret_cast<int*>(GetWindowLongPtrA(dialog, DWLP_USER)))
                *result = LOWORD(w) == apply ? IDOK : IDCANCEL;
            return TRUE;
        case reset:
            Shortcuts::restore(trial.defaults);
            SetDlgItemTextA(dialog, 1597, "");
            SendMessageA(dialog, 0x467, 0, 0);
            return TRUE;
        }
    }
    return key_message(dialog, message, w, l);
}

bool Shortcuts::exercise(HWND window)
{
    HWND combo = GetDlgItem(window, category);
    HWND list = GetDlgItem(window, commands);
    const auto n = SendMessageA(combo, CB_GETCOUNT, 0, 0);
    int found = -1, total = 0;
    for (int i = 0; i < n; ++i) {
        SendMessageA(combo, CB_SETCURSEL, i, 0);
        SendMessageA(window, WM_COMMAND, MAKEWPARAM(category, CBN_SELCHANGE), LPARAM(combo));
        auto count = SendMessageA(list, LB_GETCOUNT, 0, 0);
        total += count;
        for (int j = 0; j < count; ++j) {
            auto cmd = reinterpret_cast<const CommandClass*>(SendMessageA(list, LB_GETITEMDATA, j, 0));
            if (cmd && !std::strcmp(cmd->Get_Unique_Name(), "StopObject")) found = i;
        }
    }
    if (total != AllCommands.Count() || found < 0) {
        std::fprintf(stderr, "ra2: %ld categories, %d of %d commands, stop at %d\n",
                     long(n), total, AllCommands.Count(), found);
        return false;
    }
    const auto choose = [&] {
        SendMessageA(combo, CB_SETCURSEL, found, 0);
        SendMessageA(window, WM_COMMAND, MAKEWPARAM(category, CBN_SELCHANGE), LPARAM(combo));
        for (int j = 0; j < SendMessageA(list, LB_GETCOUNT, 0, 0); ++j) {
            auto cmd = reinterpret_cast<const CommandClass*>(SendMessageA(list, LB_GETITEMDATA, j, 0));
            if (!cmd || std::strcmp(cmd->Get_Unique_Name(), "StopObject")) continue;
            SendMessageA(list, LB_SETCURSEL, j, 0);
            SendMessageA(window, WM_COMMAND, MAKEWPARAM(commands, LBN_SELCHANGE), LPARAM(list));
            // A blocked assignment must leave the selected command unchanged.
            auto before = capture();
            if (GetFocus() != GetDlgItem(window, shortcut) || !events::push_key(SDL_SCANCODE_R)) return false;
            Windows_Message_Handler();
            SendDlgItemMessageA(window, assign, BM_CLICK, 0, 0);
            if (capture() != before) return false;
            SetFocus(GetDlgItem(window, shortcut));
            if (!events::push_key(SDL_SCANCODE_J)) return false;
            Windows_Message_Handler();
            SendDlgItemMessageA(window, assign, BM_CLICK, 0, 0);
            return capture()['J'] == "StopObject";
        }
        return false;
    };
    if (!choose()) return false;
    SendDlgItemMessageA(window, reset, BM_CLICK, 0, 0);
    if (capture() != defaults || !choose()) return false;
    std::printf("ra2: %d commands, assign StopObject to J, reset and reassign OK\n", total);
    return true;
}
} // namespace ra2::game
