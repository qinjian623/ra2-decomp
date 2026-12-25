// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "metal_batch.h"
#include "raster.h"

struct VoxelFuncArgumentStruct;
class Surface;

// The standalone portable-assembly tests retain the original array ABI.
// The ARM64 engine switches both targets to shared memory on first use.
extern unsigned char* VoxelColorTarget;
extern unsigned char* VoxelDepthTarget;

namespace ra2::gpu::voxel {
void prepare();
bool draw(const VoxelFuncArgumentStruct& arg, unsigned flags, const Byte* data, int bytes,
          Surface* mask = nullptr, int mask_x = 0, int mask_y = 0);
} // namespace ra2::gpu::voxel
