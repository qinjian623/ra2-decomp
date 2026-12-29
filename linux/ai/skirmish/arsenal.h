// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>

namespace ra2::bot {
// Call after loading the scenario. Static type data only, keyed by rules name.
// Ranges and sight are in cells, ROF in ticks, speed on the rules' 0..100 scale.
// Elite entries override the corresponding normal weapon slot.
void write_arsenal(std::ostream& out);
} // namespace ra2::bot
