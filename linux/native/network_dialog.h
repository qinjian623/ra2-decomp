// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <initializer_list>
#include "base_dialog.h"
#include "catalog.h"
#include "check.h"

namespace ra2::pixels { struct Canvas; }

namespace ra2::game {
// One menu remembers its LAN choices across the address page, the base
// setup dialog and the child process running an engine match.
struct NetworkDialog {
    static constexpr int start = 101, addresses = 116, address_button = 17186, prompt = 17185;
    static constexpr int browse = 125, browse_button = 17197;
    static constexpr int nickname = 17262;
    static constexpr int saves = 127, saves_button = 17253;
    enum class Mode { bases, scouts, duel, follow };
    Mode mode = Mode::bases;
    NetworkMatch match;
    std::string field;
    unsigned save_port = 0;

    static INT_PTR CALLBACK process(HWND, UINT, WPARAM, LPARAM);
    static void background(pixels::Canvas);
    static void tab_order(HWND, std::initializer_list<int>);
    bool populate(HWND, Entries);
    SetupResult prepare(std::vector<std::string>&);
    void append_name(std::vector<std::string>&) const;
    bool exercise(HWND, int);

private:
    BaseOptions bases;
    int join_seat = 2;
    int initial_seat = 1, initial_computers = 0;
    bool initial_river = false;
    bool river_available() const {
        return mode == Mode::follow || (mode == Mode::bases && bases.players == 2 && !bases.computers);
    }
    bool group() const { return mode == Mode::bases && bases.players > 2; }
    Entries fields;
    // Keep drafts when switching modes, including an incomplete port.
    std::string trial_port = std::to_string(bases.port), duel_port = std::to_string(match.port);
    std::string name;
    void refresh_roles(HWND);
    void refresh(HWND);
    void remember(HWND);
    void select_map(HWND);
    bool accept(HWND, bool loading = false);
};
} // namespace ra2::game
