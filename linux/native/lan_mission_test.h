// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>

enum class LanMissionStatus { playing, won, lost, draw, left, peer_left, timeout, error };

// Pass a callback to play the loaded mission, or omit it for the SDL test.
int run_lan_mission(bool host, unsigned port, int (*play)(bool host) = nullptr, bool bases = false);
// Load the same two human seats as a local replay. No lobby or IP transport.
int run_local_duel(bool host, int seed, const std::function<int()>& play);
// Report the simulation result without checking or servicing a connection.
LanMissionStatus lan_mission_outcome();
// Call once per frame, including while the other local window has focus.
LanMissionStatus step_lan_mission(bool leave = false);

// Single local player against the engine's skirmish AI. No sockets are opened.
int run_skirmish_mission(int (*play)() = nullptr);
// Restart the trial from its seed, or resume one of its skirmish saves.
bool reset_skirmish_mission(const char *save = nullptr);

// Keep two low bits per seat at 0..15. Bits 16..23 are the high bit
// for each of the eight seats. The engine uses -1 for an independent
// player and numbers actual teams from zero.
namespace ra2::game {
// Includes harvesters and surviving infantry and aircraft, as in HouseClass::AI.
bool has_forces(int seat);
unsigned team_code();
bool configure_computers(int first, int side);
inline constexpr int team_at(unsigned code, int seat)
{
    if (unsigned(seat) >= 8) return -1;
    const unsigned low = (code >> (2 * seat)) & 3u;
    const unsigned high = (code >> (16 + seat)) & 1u;
    const int value = int(low | (high << 2));
    return value <= 4 ? value - 1 : -1;
}
inline bool teamed(unsigned code, int a, int b)
{
    return a == b || (team_at(code, a) >= 0 && team_at(code, a) == team_at(code, b));
}
}

// Offline skirmishes keep the player at start 0 and AI at the following starts.
int preferred_skirmish_side();
bool sync_skirmish_sides(bool loaded);
