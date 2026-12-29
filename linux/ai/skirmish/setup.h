// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <iosfwd>
#include <string>

namespace ra2::bot {
// Call inside play_installed_menu's isolated test profile.
void list_maps(std::ostream& out);
bool start_match(const std::string& map, int seed, bool swap, std::ostream& info);
} // namespace ra2::bot
