// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <string>
#include <vector>

namespace ra2::game {
struct BaseOptions {
    int credits = 10000, difficulty = 1, sight = 0, port = 43317;
    // Offline starts follow the player and AI. LAN starts follow seat order.
    std::array<int,8> starts{1,2,3,4,5,6,7,8};
    std::array<int,8> teams{};
    // Indexed by AI number, independent of human seats, start positions and colours.
    // 0 follows difficulty, 1..3 select Easy, Normal or Hard.
    std::array<int,7> ai_levels{};
    int players = 2, seat = 1, computers = 0;
    int humans() const { return players - computers; } // LAN only
    int ai_count(const char* role) const { return role ? computers : players - 1; }
    bool resume = false, record = false, play_blue = false, air_support = false, shields = false;
    bool engine_sidebar = false, engineers = false, naval_support = false;
    bool redeploy = false, destroy_all = false, crates = false, defenses = false;
    int starting_units = 0;
    bool build_off_ally = false;
    // Alder Crossing always enables engineers and sites. Preserve the
    // independent preferences for other fields, including zero units.
    bool river = false, river_swap = false;
    int river_units = 1;
    int army_size() const { return river ? river_units : starting_units; }
    // Strait forces a navy for this field only. Keep the separate navy preference.
    bool strait = false;
    bool can_use_strait(const std::string& field) const { return !river && field.empty() && players == 2 && !computers; }
    bool tech_sites = false; // Capture sites from an external field with engineers.

    std::vector<std::string> arguments(const std::string& field, const char* role) const;
};

enum class SetupResult { pending, back, start, leave, error };

// Use the skirmish template for the base trials. A null role
// starts an offline match. The other roles are "--host" and "--join".
SetupResult base_dialog(BaseOptions& settings, const std::string& field, const char* role,
                        int test_button = 0);
bool exercise_base_dialog();
}
