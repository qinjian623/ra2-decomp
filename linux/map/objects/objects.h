// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <memory>

class Surface;
namespace ra2::game { struct Landscape; struct MapTile; }
namespace ra2::tiles { class Renderer; }

namespace ra2::objects {
struct Pose {
    unsigned frame = 0; // simulation tick
    int facing = -1; // Dir256, -1 keeps the initial map facing
    bool moving = false;
    int walked = -1; // FootClass::TotalFramesWalked, or -1 to derive from frame
    unsigned turret_frame = 0;
};

// Mount the original archives and construct this before opening a game.
// Temporary type tables are released before the constructor returns. Draw
// calls can then use the live simulation clock without changing it.
class Renderer {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Renderer(Surface& destination, const game::Landscape& map, int x, int y, int w, int h,
             tiles::Renderer* tileset = nullptr);
    ~Renderer();
    bool valid() const;
    bool animated() const;
    bool has_overlay(const game::MapTile& tile) const;
    // Native 60x30 grid. Origin is the screen center of cell (0,0).
    unsigned draw(int origin_x, int origin_y, unsigned frame = 0, bool include_mobiles = true);
    // Index in Landscape::objects. Supply the projected screen center
    // including the current altitude and subcell offsets.
    bool draw_mobile(std::size_t index, int x, int y, const Pose& pose);
};
} // namespace ra2::objects
