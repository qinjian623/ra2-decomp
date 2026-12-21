// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "encounter.h"
#include <comdef.h>

namespace ra2::simulation::encounter {
// Same rules, houses and map as the encounter. The caller places its own
// objects and removes any factories and buildings before closing the field.
bool open_field(std::vector<Tile>& cells, const Battlefield* field=nullptr);
bool step_field();
void close_field();

// Raw object graphs are only valid in this executable. Keep both ends of the
// stream private and restore only a field saved by this object.
class FieldCheckpoint {
    IStreamPtr content;
    int saved_frame = -1;

public:
    bool save();
    bool load(std::vector<Tile>& cells, const Battlefield* field=nullptr) const;
    int frame() const { return saved_frame; }
};
} // namespace ra2::simulation::encounter
