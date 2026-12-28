// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <string>

class TechnoClass;

namespace ra2::ai {
struct Vision;
bool can_command(const TechnoClass* unit);

// One line, in the current local player's view. A null result acknowledges
// queueing only. Observe the next game frames for the result of the order.
const char* issue(const Vision& view, const std::string& line);
void write_production(std::ostream& out);
} // namespace ra2::ai
