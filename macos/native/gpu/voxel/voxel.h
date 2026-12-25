// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::gpu::voxel {

// RLE_Blit uses the same clipping, depth and tint rules for SHP and cached
// voxels. Only the latter store a compact, GPU-resident indexed image.
bool cached(const void* pixels);

// Materialize the legacy RLE rows only for the CPU fallback or verification.
// For a normal SHP this leaves the pointer untouched and allocates nothing.
class Rows {
public:
    Rows(void*& pixels, int width, int height);
    ~Rows();
    Rows(const Rows&) = delete;
    Rows& operator=(const Rows&) = delete;
private:
    unsigned char* data_ = nullptr;
};

} // namespace ra2::gpu::voxel
