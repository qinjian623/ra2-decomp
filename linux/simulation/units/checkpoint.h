// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "encounter.h"
#include <comdef.h>

namespace ra2::simulation::encounter {

// Put_All saves raw engine objects. Only consume streams produced by this
// executable for its own encounter, never a user-supplied save.
bool open_saved(State& state, IStream* stream);

class Checkpoint {
    IStreamPtr content;
    int saved_frame = -1;
    Unit vehicle{}, infantry{};

public:
    bool save(const State& state);
    bool load(State& state) const;
    int frame() const { return saved_frame; }
};
} // namespace ra2::simulation::encounter
