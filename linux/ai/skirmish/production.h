// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <string>

namespace ra2::bot {
void write_production(std::ostream& out);
// nullptr acknowledges a queued event. Pass (-1, -1) to choose a visible site.
const char* produce(const std::string& name);
const char* place(int x, int y);
} // namespace ra2::bot
