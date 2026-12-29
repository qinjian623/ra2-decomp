// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <iosfwd>
#include <string>

namespace ra2::bot {
// Call inside play_installed_menu's isolated test profile.
void list_maps(std::ostream& out);
bool list_countries(std::ostream& out);
bool start_match(const std::string& map, int seed, bool swap, const std::string& player,
                 const std::string& enemy, const std::string& follow, bool fog, int seat, std::ostream& info);
// Reuse the selected map, country slots and installed archives.
bool restart_match(int seed, int seat);
} // namespace ra2::bot
