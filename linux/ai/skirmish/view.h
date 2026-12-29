// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <string>

namespace ra2::bot {
// Refresh once per simulation frame, even between player decisions.
void refresh_view();
void write_view(std::ostream& out);
// Current player's visible cells only. ore entries are [x,y,load units,ore type].
// Terrain runs are [y,first x,last x,kind], with both endpoints included.
void write_survey(std::ostream& out);
// Success means the order was queued. The engine executes it later.
const char* command(const std::string& line);
} // namespace ra2::bot
