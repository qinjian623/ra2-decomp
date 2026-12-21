// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::window {
// Returns false if the caller should use the original RGB565 rasterizer.
bool warp_frame(unsigned short* dest, const unsigned short* source, unsigned short alpha,
                int width, int height, int dest_pad, int stride, float phase, const float* sine);
void release_warp();
}
