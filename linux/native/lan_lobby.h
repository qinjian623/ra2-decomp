// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <string>
#include <vector>
#include <windows.h>
#include "pixels.h"
#include "lan_group.h"

namespace ra2::game {
// The trial returns these codes to the parent menu. For failed joins
// the host also sends the reason in NET_REJECT_JOIN's existing Why field.
enum class LanNotice {
    none = 0, mode = 20, map, starts, credits, visibility, settings,
    role, missing, unavailable, left, disconnected, failed, seat, players, incomplete,
    aircraft, shields, engineers, teams, navy, serial, redeploy, destroy_all, crates, save, progress, sentry,
    addresses, // Local configuration only, never sent to peers.
    starting_units, build_off_ally, tech_sites,
    // Local exit codes from lan_rules.py, never sent to other players.
    host_resuming = 51, host_new_game = 52
};

inline const char* lan_message(LanNotice reason)
{
    switch (reason) {
    case LanNotice::serial: return "Cannot open the selected serial port";
    case LanNotice::mode: return "Choose the same battle type";
    case LanNotice::map: return "Select the same battlefield";
    case LanNotice::starts: return "Choose the same starts for all players";
    case LanNotice::credits: return "Match starting credits";
    case LanNotice::starting_units: return "Match starting units";
    case LanNotice::build_off_ally: return "Match the build off allies setting";
    case LanNotice::visibility: return "Match map visibility";
    case LanNotice::settings: return "Use the same game settings";
    case LanNotice::aircraft: return "Match the aircraft setting";
    case LanNotice::shields: return "Match the building shield setting";
    case LanNotice::engineers: return "Match the engineer setting";
    case LanNotice::tech_sites: return "Match the tech sites setting";
    case LanNotice::teams: return "Choose the same teams";
    case LanNotice::navy: return "Match the navy setting";
    case LanNotice::save: return "Check the LAN save and seat";
    case LanNotice::progress: return "Choose the same F6 save";
    case LanNotice::host_resuming: return "Host is resuming. Click 'Resume F6 save'";
    case LanNotice::host_new_game: return "Host is starting a new game. Click 'Get rules and join'";
    case LanNotice::sentry: return "Match the sentry setting";
    case LanNotice::crates: return "Match the bonus crate setting";
    case LanNotice::redeploy: return "Match the MCV redeployment setting";
    case LanNotice::destroy_all: return "Match the victory conditions";
    case LanNotice::role: return "One player hosts, the other joins";
    case LanNotice::missing: return "No player found on this port";
    case LanNotice::unavailable: return "Check UDP port and IP settings";
    case LanNotice::left: return "The other player left";
    case LanNotice::disconnected: return "The other player stopped responding";
    case LanNotice::failed: return "Unable to start this network game";
    case LanNotice::seat: return "Choose a different seat for each player";
    case LanNotice::players: return "Choose the same number of players";
    case LanNotice::incomplete: return "Not all players joined";
    case LanNotice::addresses: return "Check LAN addresses on every computer";
    default: return nullptr;
    }
}

class LanLobby {
    static inline LanLobby* current;
    bool host, bases, testing;
    unsigned port;
    std::vector<pixels::Color> screen;
    int positions[8] = {1,2,3,4,5,6,7,8};
    bool visible = true, closed = false;
    unsigned last = ~0u, present = 0;
    bool draw(unsigned seconds);
public:
    LanLobby(bool host, unsigned port, bool bases, bool testing);
    ~LanLobby();
    LanLobby(const LanLobby&) = delete;
    LanLobby& operator=(const LanLobby&) = delete;
    static LanLobby* get() { return current; }
    LanSeats seats;
    // Indexed by zero-based house/seat colour, not by Session.Players.
    // Empty for computer seats, unnamed players and offline replays.
    std::array<std::string, 8> display_names{};
    LanNotice notice = LanNotice::none;
    bool receive(const MSG& msg);
    bool self_test() const { return testing; }
    void show_seats(unsigned mask) { present = mask; if (last != ~0u) last = ~1u; }
    bool cancelled() const { return visible && closed; }
    void playing() { visible = false; }
    bool tick(unsigned milliseconds);
    bool test(const char* action) const;
    int finish(int code);

    // Hints for explaining a rejection. They never decide acceptance.
    bool base_battle() const { return bases; }
    static unsigned army_flags(unsigned units, bool build_off_ally);
    unsigned options(bool include_army = true) const;
    int starts() const;
    LanNotice mismatch(unsigned peer_options, int peer_starts, bool other_map) const;
};
bool serial_lobby(LanLobby& ui, unsigned port, bool host, unsigned map, unsigned rules,
                  unsigned long long deadline, bool (*cancel)());
} // namespace ra2::game
