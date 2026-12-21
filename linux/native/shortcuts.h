// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <map>
#include <string>
#include <windows.h>

namespace ra2::game {
using Bindings = std::map<int, std::string>;

// Keep command pointers alive only while the original dialog is open.
class Shortcuts {
    Bindings defaults, opened;
public:
    explicit Shortcuts(const Bindings& saved);
    ~Shortcuts();
    Shortcuts(const Shortcuts&) = delete;
    Shortcuts& operator=(const Shortcuts&) = delete;
    static Bindings capture();
    // Rebind an already running session without allocating a second set of commands.
    static void restore(const Bindings& keys);
    static Bindings merge(Bindings keys, const Bindings& overrides);
    static std::string key_name(const Bindings& keys, const char* command);
    static INT_PTR CALLBACK process(HWND window, UINT message, WPARAM w, LPARAM l);
    bool exercise(HWND window);
    bool applied = false;
};
// The engine owns the command list during a trial. The temporary keyboard
// file supplies defaults, not the player's bindings at the time Esc is hit.
class TrialShortcuts {
    Bindings defaults, opened;
    bool production, base_battle, shields, briefing;
    bool network = false, diplomacy = false;
    int order_count;
    TrialShortcuts* outer;
    DLGPROC previous;
    static TrialShortcuts* active;
    static INT_PTR CALLBACK process(HWND window, UINT message, WPARAM w, LPARAM l);
public:
    TrialShortcuts(bool production, bool base_battle, int orders = 7, bool shields = false,
                   bool briefing = false);
    void use_network_keys(bool can_ally) { network = true; diplomacy = can_ally; }
    static int order_number(int key) { return key == '0' ? 10 : key >= '1' && key <= '9' ? key - '0' : 0; }
    static const char* conflict(int key);
    static bool screen_capture_key(WPARAM key);
    ~TrialShortcuts();
    TrialShortcuts(const TrialShortcuts&) = delete;
    TrialShortcuts& operator=(const TrialShortcuts&) = delete;
};
} // namespace ra2::game
