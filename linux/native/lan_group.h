// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
class LanLobby;
// SAVEGAME is a synchronized request and acknowledgement in this version.
constexpr unsigned pair_version = 0x53434f07, group_version = 0x53434f08;

// Seat numbers are zero-based here. The engine keeps this computer in
// Session.Players[0] on every machine, but assigns house IDs by colour.
struct LanSeats {
    int count = 2; // human peers, including the local player
    int local = 0;
    int computers = 0;
    int total() const { return count + computers; }
    unsigned population() const { return unsigned(count) | (unsigned(computers) << 4); }
    int index(int seat) const { return seat == local ? 0 : seat < local ? seat + 1 : seat; }
    int seat(int player) const { return !player ? local : player <= local ? player - 1 : player; }
    int country(int seat) const { return seat % 2; }
    const char* label() const;
    const char* name(int seat) const;
    const wchar_t* wide(int seat) const;
    static LanSeats read(bool host, bool bases);
};

bool group_lobby(LanLobby& ui, unsigned map, unsigned rules, unsigned long long deadline, bool (*cancel)());
} // namespace ra2::game
