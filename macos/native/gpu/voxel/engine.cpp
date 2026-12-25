// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#include "always.h"
#include "rect.h"
#include "surface.h"
#include "voxlib.h"
#include "voxel/engine.h"
#include <cstring>

unsigned char* VoxelDepthTarget = VoxelDrawZBuffer;

namespace ra2::gpu::voxel {
static_assert(VOXEL_BITMAP_WIDTH == side && VOXEL_BITMAP_HEIGHT == side && VOXEL_BITMAP_BPP == 1);
static_assert(sizeof(VoxelNormalTranslateTable) == 256 && sizeof(VoxelPaletteTranslateTable) == 8192);

void prepare()
{
    if (VoxelColorTarget != VoxelDrawBuffer || !active()) return;
    auto* color = static_cast<Byte*>(allocate(area));
    auto* depth = static_cast<Byte*>(allocate(area));
    if (!color || !depth) {
        release(color);
        release(depth);
        return;
    }
    // The renderer may have been enabled after a CPU-only level or test.
    std::memcpy(color, VoxelDrawBuffer, area);
    std::memcpy(depth, VoxelDrawZBuffer, area);
    VoxelColorTarget = color;
    VoxelDepthTarget = depth;
    struct Buffers {
        ~Buffers() {
            release(VoxelColorTarget);
            release(VoxelDepthTarget);
            VoxelColorTarget = VoxelDrawBuffer;
            VoxelDepthTarget = VoxelDrawZBuffer;
        }
    };
    static Buffers lifetime;
}

bool draw(const VoxelFuncArgumentStruct& a, unsigned flags, const Byte* data, int bytes,
          Surface* mask, int mask_x, int mask_y)
{
    if (!active() || VoxelColorTarget == VoxelDrawBuffer || !data || bytes <= 0) return false;
    DrawLock lock;
    Layer l{};
    l.start = a.StartIndex;
    l.step_x = a.StrideX;
    l.step_y = a.StrideY;
    l.nx = a.XSize;
    l.ny = a.YSize;
    l.nz = a.ZSize;
    l.flags = flags;
    const bool silhouette = flags == shadow;
    const bool depth = (flags & 2u) != 0;
    l.offsets = unsigned(((silhouette || (flags & 1u)) ? a.EndOffset : a.StartOffset) - data);
    if (!silhouette) l.spans = unsigned(a.DataOffset - data);
    const auto& m = a.TransformMatrix;
    for (int i = 0; i < (silhouette ? 3 : 4); ++i) {
        l.x[i] = m[i].I;
        l.y[i] = m[i].J;
        if (depth) l.z[i] = m[i].K;
    }

    Input input{data, std::size_t(bytes), VoxelPaletteTranslateTable[0], VoxelNormalTranslateTable, nullptr};
    // The plain ASM path only initializes 255-ZSize entries. A tall VXL can
    // read the previous tail, so retain this state across all CPU/GPU calls
    // and send the original table only when that tail could be visible.
    if (!silhouette) {
        bool plain = !depth && (flags & 8u);
        int count = plain ? 255 - a.ZSize : a.ZSize;
        for (int i = 0; i < count; ++i) {
            VoxelPixelDeltaTable[i][0] = short(i * m[3].I);
            VoxelPixelDeltaTable[i][1] = short(i * m[3].J);
        }
        if (count < a.ZSize)
            input.deltas = reinterpret_cast<const Byte*>(VoxelPixelDeltaTable);
    }

    if (mask) {
        if (mask->Get_Width() <= 0 || mask->Get_Height() <= 0 ||
            (mask->Bytes_Per_Pixel() != 1 && mask->Bytes_Per_Pixel() != 2) ||
            mask->Stride() < mask->Get_Width() * mask->Bytes_Per_Pixel()) return false;
        l.mask_x = mask_x;
        l.mask_y = mask_y;
        l.mask_w = mask->Get_Width();
        l.mask_h = mask->Get_Height();
        l.mask_stride = mask->Stride();
        l.mask_bpp = mask->Bytes_Per_Pixel();
        input.mask = static_cast<const Byte*>(mask->Lock());
        if (!input.mask) return false;
    }
    bool ok = render({VoxelColorTarget, VoxelDepthTarget}, l, input);
    if (mask) mask->Unlock();
    return ok;
}
} // namespace ra2::gpu::voxel
