// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <memory>

class Surface;
class ConvertClass;

namespace ra2::voxel {
struct Pose {
    unsigned frame = 0;
    unsigned facing = 8; // Dir32, clockwise from north (east = 8).
    bool shadow = false;
    bool depth = false;
    bool lighting = true;
    const std::array<unsigned char,256>* remap = nullptr;
    float forward = 0; // offset in model pixels, used by turret and barrel
    ConvertClass* drawer = nullptr; // optional RGB565 house palette
};

// Read a VXL/HVA pair and its lighting tables through the mounted game files.
// A null HVA explicitly requests a static model. An optional theater unit
// palette (e.g. UNITTEM.PAL) replaces the RGB colors in the VPL. If vpl
// is null, generate the lighting table from the embedded or unit palette.
class Model {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    Model(const char* vxl, const char* hva, const char* vpl = "VOXELS.VPL",
          const char* unit_palette = nullptr);
    ~Model();
    bool valid() const;
    unsigned frames() const;
    unsigned layers() const;
    // Use between game draw calls on the display thread. Coordinates are
    // the model's origin in the RGB565 target, not its upper-left corner.
    bool draw(Surface& target, int x, int y, const Pose& pose = {});
    bool draw_clipped(Surface& target, int x, int y, int left, int top,
                      int width, int height, const Pose& pose = {});
};
} // namespace ra2::voxel
