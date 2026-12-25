// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

// Indexed surface resampling in src/interpal.cpp and src/winasm.asm.
using Byte = unsigned char;
extern "C" Byte PaletteInterpolationTable[256][256];

namespace {
void expand(const Byte *src, Byte *dest, int width)
{
    for (int x = 0; x < width; ++x) {
        dest[2 * x] = src[x];
        dest[2 * x + 1] = x + 1 < width ? PaletteInterpolationTable[src[x + 1]][src[x]] : 0;
    }
}
} // namespace

extern "C" {
void Asm_Interpolate(Byte *src, Byte *dest, int lines, int width, int stride)
{
    for (int y = 0; y < lines; ++y)
        expand(src + y * width, dest + y * stride, width);
}

void Asm_Interpolate_Line_Double(Byte *src, Byte *dest, int lines, int width, int stride)
{
    for (int y = 0; y < lines; ++y) {
        auto *row = dest + y * stride;
        expand(src + y * width, row, width);
        for (int x = 0; x < 2 * width; ++x)
            row[stride / 2 + x] = row[x];
    }
}

void Asm_Interpolate_Line_Interpolate(Byte *src, Byte *dest, int lines, int width, int stride)
{
    // The caller supplies twice the destination pitch. The final source
    // row has no neighbour: do not read a nonexistent scanline beyond it.
    for (int y = 0; y < lines; ++y) {
        auto *row = dest + y * stride;
        expand(src + y * width, row, width);
        if (y) {
            for (int x = 0; x < 2 * width; ++x)
                row[x - stride / 2] = PaletteInterpolationTable[row[x]][row[x - stride]];
        }
    }
}
} // extern "C"
