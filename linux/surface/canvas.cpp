// SPDX-License-Identifier: GPL-3.0-or-later
#include "canvas.h"

#include <climits>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>

// Keep the standalone preview's classes separate from the full game's ABI.
namespace ra2::raster {
#include "bsurface.h"
#include "blitter.h"
#include "blitters.inc"

using std::swap;

// The VC6 routine is rep stosd. A row can start on a two-byte boundary, so
// don't assume the destination is aligned for a 32-bit store.
static void *surface_quick_fill(void *dest, int count, std::uint32_t color)
{
    auto *out = static_cast<unsigned char *>(dest);
    for (int i = 0; i < count; ++i) {
        std::memcpy(out, &color, sizeof(color));
        out += sizeof(color);
    }
    return out;
}

// BSurface-to-BSurface subset of Bit_Blit. No palette, alpha or depth planes.
// The caller takes a snapshot if the two views share storage.
static bool Bit_Blit(Surface &dest, Rect to, const Surface &source, Rect from, const Blitter &blitter)
{
    void *out, *in;
    bool overlap;
    if (dest.Bytes_Per_Pixel() != source.Bytes_Per_Pixel() || to.Width != from.Width ||
        to.Height != from.Height ||
        !XSurface::Prep_For_Blit(dest, to, source, from, overlap, out, in))
        return false;

    for (int row = 0; row < to.Height; ++row) {
        blitter.BlitForward(static_cast<char *>(out) + row * dest.Stride(),
                            static_cast<char *>(in) + row * source.Stride(), to.Width);
    }
    source.Unlock();
    dest.Unlock();
    return true;
}

#include "xsurface.inc"
} // namespace ra2::raster

namespace ra2 {
using raster::Rect;

Canvas16::Canvas16(std::vector<Pixel> &pixels, int width, int height)
    : pixels_(pixels), width_(width), height_(height)
{
    // BSurface stores the stride and the byte count as signed int.
    if (width <= 0 || height <= 0 || width > INT_MAX / 2 / height ||
        pixels.size() != static_cast<std::size_t>(width) * height)
        throw std::invalid_argument("Invalid 16-bit canvas dimensions");
}

raster::BSurface Canvas16::view() const
{
    if (pixels_.size() != static_cast<std::size_t>(width_) * height_)
        throw std::logic_error("Canvas backing vector resized");
    return {width_, height_, 2, pixels_.data()};
}

bool Canvas16::intersects(int x, int y, int w, int h) const
{
    return w > 0 && h > 0 && x < width_ && y < height_ && x > -w && y > -h &&
           x <= INT_MAX - w && y <= INT_MAX - h;
}

bool Canvas16::fill(Pixel color)
{
    return view().Fill(color);
}

bool Canvas16::fill_rect(int x, int y, int w, int h, Pixel color)
{
    if (!intersects(x, y, w, h))
        return false;
    auto surface = view();
    return surface.Fill_Rect(surface.Get_Rect(), Rect(x, y, w, h), color);
}

bool Canvas16::rect(int x, int y, int w, int h, Pixel color)
{
    return intersects(x, y, w, h) && view().Draw_Rect(Rect(x, y, w, h), color);
}

bool Canvas16::line(int x1, int y1, int x2, int y2, Pixel color)
{
    return view().Draw_Line({x1, y1}, {x2, y2}, color);
}

bool Canvas16::pixel(int x, int y, Pixel color)
{
    auto surface = view();
    return surface.Put_Pixel_Clip({x, y}, color, surface.Get_Rect());
}

Canvas16::Pixel Canvas16::pixel(int x, int y) const
{
    auto surface = view();
    return static_cast<Pixel>(surface.Get_Pixel_Clip({x, y}, surface.Get_Rect()));
}

bool Canvas16::blit(int x, int y, const Canvas16 &source, bool transparent)
{
    if (!intersects(x, y, source.width_, source.height_))
        return false;
    if (&pixels_ == &source.pixels_) {
        auto snapshot = source.pixels_;
        return blit(x, y, Canvas16(snapshot, source.width_, source.height_), transparent);
    }
    auto from = source.view();
    return view().Blit_From(Rect(x, y, source.width_, source.height_), from, from.Get_Rect(),
                            transparent);
}
} // namespace ra2
