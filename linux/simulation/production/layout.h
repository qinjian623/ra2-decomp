// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include "../units/battlefield.h"

namespace ra2::simulation::production {
// The defaults describe the original 940-cell practice field. A user map
// supplies starts and terrain, not buildings, ore, teams or starting credits.
struct Layout {
    game::MapPoint home{16,18}, away{27,14}, vehicle{18,17}, infantry{18,21};
    std::array<game::MapPoint,6> ore{{{23,23},{24,23},{25,23},{23,24},{24,24},{25,24}}};
    bool two_bases=true;
    std::uint64_t map_id=0;
};

// Called on the initialized MapClass, before the first building is placed.
bool plan(Layout& layout, const encounter::Battlefield& field);
bool flat_site(int x, int y, int width, int height, bool exit);
} // namespace ra2::simulation::production
