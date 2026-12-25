// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

// Use the engine's actual pointer-sized fields and Vector3i16 definition.
#include "always.h"
#include "rect.h"
#include "voxlib.h"

// The ARM64 engine can select a shared Metal buffer. CPU-only sessions and
// the portable rasterizer tests keep using the original array.
unsigned char *VoxelColorTarget = VoxelDrawBuffer;

// The six rasterizers used by the engine in src/ra2asm/winasm.asm.
namespace {
inline unsigned packed_xy(unsigned short x, unsigned short y)
{
    return x | (unsigned(y) << 16);
}

// VXL files contain unaligned little-endian byte offsets, even on a 64-bit host.
inline unsigned voxel_offset(const unsigned char *table, int index)
{
    const auto *p = table + index * 4;
    return p[0] | (p[1] << 8) | (p[2] << 16) | (unsigned(p[3]) << 24);
}

template<bool Reverse, bool Normals, bool Lighting>
void draw_voxels(VoxelFuncArgumentStruct &s)
{
    constexpr unsigned step = Normals ? 2 : 1;
    auto &m = s.TransformMatrix;
    const auto vector = [&](int i) { return packed_xy(m[i].I, m[i].J); };
    const unsigned dx = vector(1), dy = vector(2), dz = vector(3);

    // The normal and plain routines use different table lengths in YR.
    const unsigned entries = Normals ? s.ZSize : 255u - s.ZSize;
    for (unsigned i = 0; i < entries; ++i) {
        VoxelPixelDeltaTable[i][0] = static_cast<short>(i * m[3].I);
        VoxelPixelDeltaTable[i][1] = static_cast<short>(i * m[3].J);
    }
    const auto delta = [](unsigned n) {
        return packed_xy(VoxelPixelDeltaTable[n][0], VoxelPixelDeltaTable[n][1]);
    };

    // X and Y share one 32-bit register in the original. Preserve the carry
    // between their 8.8 fixed-point values, including for negative strides.
    unsigned row = vector(0);
    for (unsigned y = 0; y < s.YSize; ++y, row += dy) {
        unsigned column = row;
        int index = s.StartIndex;
        for (unsigned x = 0; x < s.XSize; ++x, index += s.StrideX, column += dx) {
            m[0].I = static_cast<unsigned short>(column);
            m[0].J = static_cast<unsigned short>(column >> 16);
            unsigned pos = voxel_offset(Reverse ? s.EndOffset : s.StartOffset, index);
            if (pos & 0x80000000u)
                continue;

            // Each validated span is [skip, count, pixels..., count]. The
            // end offset is inclusive; reverse drawing starts at its trailer.
            unsigned pixel = column;
            unsigned remaining = s.ZSize;
            while (remaining) {
                const unsigned count = s.DataOffset[Reverse ? pos : pos + 1];
                const unsigned run = Reverse ? pos - count * step - 2 : pos;
                const unsigned skip = s.DataOffset[run];
                if (!(skip + count) || skip + count > remaining)
                    break;
                remaining -= skip + count;
                if (!Reverse)
                    pixel += delta(skip);
                for (unsigned i = 0; i < count; ++i) {
                    const unsigned k = Reverse ? count - 1 - i : i;
                    const auto *src = s.DataOffset + run + 2 + k * step;
                    unsigned char color = src[0];
                    if constexpr (Lighting)
                        color = VoxelPaletteTranslateTable[VoxelNormalTranslateTable[src[1]]][color];
                    const unsigned offset = ((pixel >> 8) & 255u) | ((pixel >> 16) & 0xff00u);
                    VoxelColorTarget[offset] = color;
                    pixel += dz;
                }
                if (Reverse)
                    pixel += delta(skip);
                pos = Reverse ? run - 1 : run + 3 + count * step;
            }
        }
        s.StartIndex += s.StrideY;
    }
}
} // namespace

extern "C" {
void Draw_Voxel_Regular_ASM(VoxelFuncArgumentStruct *s)
{
    draw_voxels<false, false, false>(*s);
}

void Draw_Voxel_Reverse_ASM(VoxelFuncArgumentStruct *s)
{
    draw_voxels<true, false, false>(*s);
}

void Draw_Voxel_Regular_Normals_ASM(VoxelFuncArgumentStruct *s)
{
    draw_voxels<false, true, false>(*s);
}

void Draw_Voxel_Reverse_Normals_ASM(VoxelFuncArgumentStruct *s)
{
    draw_voxels<true, true, false>(*s);
}

void Draw_Voxel_Regular_Lighting_Normals_ASM(VoxelFuncArgumentStruct *s)
{
    draw_voxels<false, true, true>(*s);
}

void Draw_Voxel_Reverse_Lighting_Normals_ASM(VoxelFuncArgumentStruct *s)
{
    draw_voxels<true, true, true>(*s);
}
} // extern "C"
