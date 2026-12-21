// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

class ConvertClass;
class ShapeSet;

namespace ra2::objects {
// Resolved before the trial mounts its generated archives. Nothing here
// replaces an ObjectType or participates in simulation, saves or replay IDs.
struct SceneryImage {
    const ShapeSet* shape = nullptr;
    ConvertClass* drawer = nullptr;
    int frames = 0;
    // A valid sheet can omit the shadow of just one damage state.
    std::array<bool, 4> shadows{};
    bool shelter = false;

    int frame(int n) const
    {
        // The generated shelter uses 0/1 for intact/damaged and 2/3 when
        // occupied. A two-state local sheet still shows the right damage.
        if (n >= 0 && n < frames) return n;
        return shelter && frames > 1 ? (n & 1) : 0;
    }
};

struct SceneryLayer {
    const SceneryImage* const* cells;
    int width, height;
    unsigned trees, shelters;

    const SceneryImage* at(int x, int y, bool house)
    {
        if (unsigned(x) >= unsigned(width) || unsigned(y) >= unsigned(height)) return nullptr;
        const auto* image = cells[y * width + x];
        if (!image || image->shelter != house) return nullptr;
        ++(house ? shelters : trees);
        return image;
    }
};
inline SceneryLayer* scenery_layer = nullptr;
}
