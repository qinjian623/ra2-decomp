// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"
#include "wave.h"

namespace ra2::gpu::wave {

inline Target target(Surface& surface, void* pixels, ZBuffer& depth) {
    const int pitch = depth.Get_Buffer_Width();
    const int count = pitch * depth.Get_Bounds().Height;
    const auto base = depth.Get_Buffer_End() - count * sizeof(unsigned short);
    const auto first = depth.Get_Buffer_Offset(Point2D(0, 0));
    return {static_cast<unsigned short*>(pixels), surface.Get_Width(), surface.Get_Height(),
            surface.Stride() / 2, reinterpret_cast<const unsigned short*>(base), count, pitch,
            int((first - base) / sizeof(unsigned short)), depth.Get_Scroll()};
}

inline bool submit(Surface& surface, void* pixels, ZBuffer& depth, const Rect& clip,
                   const Point2D& center, const Point2D& start, const Point2D* vertices,
                   int count, int tactical_y, int z_height, Mode mode, int phase,
                   const short* sine, int sine_size, const int* shifts, const int* strengths,
                   int& raster_count, int& raster_base) {
    if (count <= 0 || count > 6 || !vertices) return false;
    Point points[6];
    for (int i = 0; i < count; ++i) points[i] = {vertices[i].X, vertices[i].Y};
    Outline shape;
    if (!outline(shape, points, count)) return false;
    if (shape.count <= 0) return true;
    const Beam beam{mode, center.X - start.X, center.Y - start.Y, center.X, center.Y,
                    clip.X, clip.Y, clip.Width, clip.Height, tactical_y, z_height,
                    phase, sine, sine_size, shifts, strengths};
    if (!paint(target(surface, pixels, depth), shape, beam)) return false;
    // Preserve the non-pointer fields normally populated by Rasterize_Polygon.
    raster_count = shape.count;
    raster_base = shape.base_y;
    return true;
}

} // namespace ra2::gpu::wave
