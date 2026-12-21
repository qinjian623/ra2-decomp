// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace ra2::game {
struct UnitArtChoice {
    std::string kind, type, section, file, details;
    std::vector<std::string> roles;
    std::string recommended;  // One suggested role, without restricting manual choices.
};

// Call outside a game. Opens the same local MIX files as the trial, without
// loading game rules into the engine or changing the user's profile.
std::vector<UnitArtChoice> unit_art_choices();
int list_unit_art(bool profile_only = false);
} // namespace ra2::game
