// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

class Surface;

namespace ra2::tiles {
// In the order used by Init_Theater. The caller owns mounted MIX files.
std::vector<std::string> theater_archives(const char* theater);

struct Point { int x, y; };
// Project a cell center relative to (0,0) using the game's tactical camera.
Point project(int cell_x, int cell_y, int level = 0);

struct TileInfo {
    int land; // LandType from the original Land_Type() table.
    int ramp; // RampType from this subtile.
    int height; // TMP relative height, not the map's cell height.
    int resolved_id, subtile;
};

// For simulation or inspection without a window, palette or display.
// Mount the theater's MIX files first. Uses the same raw map IDs as draw().
class TerrainCatalog {
    friend class Renderer;
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit TerrainCatalog(const char* theater);
    ~TerrainCatalog();
    bool valid() const;
    // Missing, empty or invalid records never imply passable land.
    std::optional<TileInfo> lookup(int id, int subtile);
    // Keep the palette and all previously looked up tiles after unmounting
    // a map's own data directory. Never resolve a missing tile elsewhere.
    void freeze();
};

// A trial keeps its generated rules, bridges and collision map. Draw
// available local tiles over those cells with the theater's ISO palette.
class FieldArt {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    // Chapter zero supplies the common field for single-map sessions.
    FieldArt(Surface& target, const char* theater, std::istream& cells, unsigned chapter = 0);
    static void select(unsigned chapter);
    ~FieldArt();
    int count() const;
    unsigned draws() const;
};

// Draw original 60x30 TMP tiles into a running RGB565 display. Use on the
// game thread only. The destination must outlive this renderer.
class Renderer {
    friend class TacticalView;
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    using Palette = std::array<std::uint8_t, 768>; // 6-bit RGB as stored in .PAL
    Renderer(Surface& destination, const char* theater,
             std::shared_ptr<const TerrainCatalog> custom = {});
    Renderer(Surface& destination, const Palette& palette);
    ~Renderer();
    bool valid() const;
    bool set_clip(int x, int y, int width, int height);
    void begin_frame(); // Reset depth without changing the destination.
    // For a single TMP file or a test palette. The original engine stores
    // each filename in 16 bytes, including the terminating zero.
    bool load(int id, const char* filename);
    // TMP slope index used by ore overlays. Returns zero for a flat or absent tile.
    int ramp(int id, int subtile);
    // Give the top-left corner of the projected diamond after elevation.
    // Returns false for missing files or subtiles. 'id' is the tile index
    // saved in IsoMapPack5, before LastTilesInSet adjustments.
    bool draw(int id, int subtile, int left, int top, int level = 0, int brightness = 1000);
};

// Draw the active simulation's cells through Tactical::Draw_Tiles. The
// origin is the destination pixel at the center of cell (0,0) on level 0.
// radius is half the height of a displayed tile (15 at the native scale).
// A null theater explicitly selects the generated test tile.
class TacticalView {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    TacticalView(Surface& destination, const char* theater,
                 int x, int y, int width, int height, int radius = 15);
    ~TacticalView();
    bool valid() const;
    bool draw(int cx, int cy);
};
} // namespace ra2::tiles
