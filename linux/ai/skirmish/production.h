// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <string>

namespace ra2::bot {
void write_production(std::ostream& out);
// One visible placement per unlocked, queueable naval yard, keyed by rules ID.
void write_sites(std::ostream& out);
// nullptr acknowledges a queued event. Pass (-1, -1) to choose a visible site.
const char* produce(const std::string& name, bool check_only = false);
const char* place(int x, int y, bool check_only = false);
// Grow the base towards a surveyed cell. The target need not be buildable.
const char* place_near(int x, int y, bool check_only = false);
// Cancel only the completed building reported by "ready" if no site remains.
const char* cancel_ready(bool check_only = false);
} // namespace ra2::bot
