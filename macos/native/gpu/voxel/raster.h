// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>

namespace ra2::gpu::voxel {
using Byte = unsigned char;
constexpr unsigned side = 256;
constexpr unsigned area = side * side;
constexpr unsigned shadow = 16;
constexpr unsigned cache_size = 12 * 1024 * 1024;

// Kept scalar to match Metal's constant buffer packing. Coordinates are
// unsigned 8.8, the three steps are signed 8.8 stored in the low 16 bits.
struct Layer {
    int start, step_x, step_y;
    unsigned nx, ny, nz, flags, offsets, spans;
    unsigned x[4], y[4], z[4];
    int mask_x, mask_y;
    unsigned mask_w, mask_h, mask_stride, mask_bpp;
    unsigned left, top;
};

struct Input {
    const Byte* data;
    std::size_t size;
    const Byte* palette;
    const Byte* normals;
    const Byte* mask;
    const Byte* deltas = nullptr;
};

struct Target {
    Byte* color;
    Byte* depth;
};

bool clear(Target target, unsigned x, unsigned y, unsigned w, unsigned h, bool depth);
bool render(Target target, Layer layer, const Input& input);
Byte* save(const Byte* color, unsigned x, unsigned y, unsigned w, unsigned h, unsigned offset);

} // namespace ra2::gpu::voxel
