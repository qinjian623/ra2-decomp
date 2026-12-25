// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"

namespace ra2::gpu::cinematic {
struct View {
    int pitch, stride, width, height, columns, rows;
    int x, y, visible_width, visible_height;
};
struct Palette {
    const void* rgb;
    int red_left, red_right, green_left, green_right, blue_left, blue_right;
};

// Input is a decoded RGB565 frame or byte indices with a 256-entry RGB table.
// The destination pointer already points at the clipped top-left pixel.
bool draw(void* dst, const void* src, View view, Palette palette = {});
} // namespace ra2::gpu::cinematic
