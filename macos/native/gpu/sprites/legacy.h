// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "metal_batch.h"
#include "sprites.h"
#include "voxel/voxel.h"

namespace ra2::gpu::sprites {

template<class T>
Ring ring(T* buffer, std::uintptr_t position) {
    if (!buffer || !position) return {};
    const unsigned stride = buffer->Get_Buffer_Width();
    const unsigned size = stride * buffer->Get_Bounds().Height;
    const auto end = buffer->Get_Buffer_End();
    const auto base = end - sizeof(unsigned short) * std::uintptr_t(size);
    if (position < base || position >= end || ((position - base) & 1)) return {};
    return {reinterpret_cast<unsigned short*>(base), size, unsigned((position - base) / 2), stride};
}

} // namespace ra2::gpu::sprites
