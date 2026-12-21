// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::raster {
// src/ra2asm/cell.asm walks a scrolling 16-bit alpha buffer. The skip value
// is 0xfe even in the wrapped part of a row, and 0xff is a real pixel.
template <class Buffer, class Point, class Rectangle>
void draw_shroud(Buffer &alpha, int tactical_y, Point const &position, Rectangle const &clip,
                 Rectangle const &frame, const unsigned char *pixels)
{
    const int x = position.X + frame.X, y = position.Y + frame.Y;
    const int left = x < clip.X ? clip.X : x;
    const int top = y < clip.Y ? clip.Y : y;
    const int right = x + frame.Width < clip.X + clip.Width ? x + frame.Width : clip.X + clip.Width;
    const int bottom = y + frame.Height < clip.Y + clip.Height ? y + frame.Height : clip.Y + clip.Height;
    if (!pixels || left >= right || top >= bottom)
        return;

    unsigned row = alpha.Get_Buffer_Offset(Point{left, top - tactical_y});
    const unsigned stride = alpha.Get_Buffer_Width() * sizeof(unsigned short);
    for (int j = top; j < bottom; ++j) {
        auto src = pixels + (j - y) * frame.Width + (left - x);
        unsigned dst = row;
        for (int i = left; i < right; ++i, ++src) {
            if (*src != 0xfe)
                *reinterpret_cast<unsigned short *>(dst) = *src;
            dst = alpha.Wrap_Overflow(dst + sizeof(unsigned short));
        }
        row = alpha.Wrap_Overflow(row + stride);
    }
}
} // namespace ra2::raster
