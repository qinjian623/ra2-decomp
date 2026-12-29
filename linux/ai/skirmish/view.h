// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <string>

namespace ra2::bot {
// Refresh once per simulation frame, even between player decisions.
void refresh_view();
void write_view(std::ostream& out);
// Success means the order was queued. The engine executes it later.
const char* command(const std::string& line);
} // namespace ra2::bot
