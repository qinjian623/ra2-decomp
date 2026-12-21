// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class IsometricTileTypeClass;
class LightConvertClass;

namespace ra2::tiles {
// For the lifetime of one offline or IPX trial. This table is read by
// CellClass while drawing and never participates in simulation or saves.
struct FieldTile {
    IsometricTileTypeClass* type;
    int subtile;
};

struct FieldLayer {
    const FieldTile* cells;
    LightConvertClass* drawer;
    int width, height;
    unsigned drawn;

    const FieldTile* at(int x, int y) const
    {
        if (unsigned(x) >= unsigned(width) || unsigned(y) >= unsigned(height)) return nullptr;
        const auto& tile = cells[y * width + x];
        return tile.type ? &tile : nullptr;
    }
};
inline FieldLayer* field_layer = nullptr;
}
