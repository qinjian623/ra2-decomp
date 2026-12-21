// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace ra2 {
namespace raster {
class BSurface;
}

// A tightly packed 16-bit framebuffer view. The caller owns the vector and
// must keep it alive, at the same size, for the lifetime of the canvas.
class Canvas16 {
public:
    using Pixel = std::uint16_t;
    Canvas16(std::vector<Pixel> &pixels, int width, int height);

    bool fill(Pixel color);
    bool fill_rect(int x, int y, int w, int h, Pixel color);
    bool rect(int x, int y, int w, int h, Pixel color);
    bool line(int x1, int y1, int x2, int y2, Pixel color);
    bool pixel(int x, int y, Pixel color);
    Pixel pixel(int x, int y) const;
    // Transparent blits leave destination pixels untouched at source color 0.
    bool blit(int x, int y, const Canvas16 &source, bool transparent = false);

private:
    std::vector<Pixel> &pixels_;
    int width_, height_;

    raster::BSurface view() const;
    bool intersects(int x, int y, int w, int h) const;
};
} // namespace ra2
