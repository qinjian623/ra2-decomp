// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "surface_ops.h"
#include <vector>
namespace ra2::gpu {
struct PointColor {
    unsigned x, y, color;
};
bool sparks(void* dst, int pitch, int height, std::vector<PointColor>& points);
bool particle(void* dst, const void* alpha, const void* depth, int z, int r, int g, int b);
bool ellipse(void* dst, int pitch, int w, int h, int cx, int cy, int rx, int ry,
             int x, int y, int width, int height, unsigned color);
bool fade_credits(void* dst, int pitch, int w, int h);
bool indexed(void* dst, int pitch, int bpp, int w, int h, const void* src, int stride,
             const unsigned short* palette, bool reverse);
}
