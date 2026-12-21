// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "production.h"
#include "../units/field.h"

namespace ra2::simulation::production {
class Checkpoint {
    encounter::FieldCheckpoint field;
    // The original save contains the houses, factories, squads and orders.
    // Keep the test opponent's schedule alongside the object graph.
    bool battle = false;
    std::uint64_t map_id = 0;
    int squads = 0, next_infantry = 0, next_vehicle = 0;

public:
    int frame() const { return field.frame(); }
    bool save();
    bool load(State& state) const;
};
} // namespace ra2::simulation::production
