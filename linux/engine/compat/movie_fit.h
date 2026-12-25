// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#ifdef __APPLE__
#include "cinematic/frame.h"
#endif

struct BinkInfo;
namespace ra2::movie {
struct Area { int x, y, width, height; };

// Keep small clips at native size unless the user requested stretching.
inline Area fit(int width, int height, int across, int down, bool stretch = false)
{
    if (width <= 0 || height <= 0 || across <= 0 || down <= 0) return {};
    if (stretch || width > across || height > down) {
        if (1LL * width * down >= 1LL * height * across) {
            height = int((1LL * height * across + width / 2) / width);
            width = across;
            if (!height) height = 1;
        } else {
            width = int((1LL * width * down + height / 2) / height);
            height = down;
            if (!width) width = 1;
        }
    }
    return {(across-width)/2, (down-height)/2, width, height};
}

// Both decoders retain the original samples between frames. Convert indexed
// pixels, if needed, while shrinking the visible part into a 16-bit surface.
// The destination may be unaligned. Strides count bytes, dimensions pixels.
inline void copy_frame(void* dst, int pitch, int width, int height,
                       const void* src, int stride, int cols, int rows,
                       const Area& visible, const unsigned short* palette = nullptr)
{
    if (!dst || !src || width <= 0 || height <= 0 || cols <= 0 || rows <= 0 ||
        visible.x < 0 || visible.y < 0 || visible.width <= 0 || visible.height <= 0 ||
        visible.width > width-visible.x || visible.height > height-visible.y ||
        visible.width > pitch/2 || cols > stride/(palette ? 1 : 2)) return;

#ifdef __APPLE__
    // Indexed VQA frames use their original RGB palette in Draw_Buffered_Frame.
    // A preconverted palette reaches this helper only for CPU comparisons.
    gpu::Verify verify;
    if (!palette && gpu::active()) {
        if (gpu::cinematic::draw(dst, src, {pitch, stride, width, height, cols, rows,
                                          visible.x, visible.y, visible.width, visible.height})) {
            if (!gpu::verifying()) return;
        } else {
            gpu::fallback(gpu::Family::cinematic);
        }
    }
#endif

    // Sample pixel centers. Carry the horizontal remainder so that the
    // inner loop uses additions and has no per-pixel division.
    const int first = visible.x * cols + cols/2;
    const int start = first / width, rest = first % width;
    const int step = cols / width, extra = cols % width;
    for (int y = 0; y < visible.height; ++y) {
        const int sy = ((visible.y + y) * rows + rows/2) / height;
        const auto* in = static_cast<const unsigned char*>(src) + size_t(sy) * stride;
        auto* out = static_cast<unsigned char*>(dst) + size_t(y) * pitch;
        if (!palette && cols == width) {
            std::memcpy(out, in + 2*start, 2*visible.width);
            continue;
        }
        int sx = start, fraction = rest;
        for (int x = 0; x < visible.width; ++x) {
            if (palette) std::memcpy(out + 2*x, &palette[in[sx]], 2);
            else std::memcpy(out + 2*x, in + 2*sx, 2);
            sx += step;
            fraction += extra;
            if (fraction >= width) {
                fraction -= width;
                ++sx;
            }
        }
    }
}

// Only full-screen Bink playback opts into scaling. The radar, interface
// animations and callers of BinkCopyToBuffer retain their own clipping.
void set_display_size(BinkInfo* info, int width, int height);

// The handle points to the beginning of one movie in a larger MIX.
BinkInfo* open_bink_member(void* handle, int length);
} // namespace ra2::movie
