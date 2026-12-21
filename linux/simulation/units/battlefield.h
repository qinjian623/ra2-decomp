// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <optional>
#include <vector>
#include "../../native/landscape.h"
#include "../../map/tiles/tiles.h"

namespace ra2::simulation::encounter {
// The map stores heights and tile IDs, while passability and ramps come from
// the corresponding theater's TMP files. Keep them separate when art is absent.
struct Battlefield {
    game::Landscape map;
    std::vector<std::optional<tiles::TileInfo>> terrain;
    int known = 0;
    std::shared_ptr<tiles::TerrainCatalog> custom;
};
} // namespace ra2::simulation::encounter
