// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace ra2::gpu::sprites {

// Shared by the staged blitters and the Metal shader. The concrete blitter
// selected by ConvertClass is authoritative, even for combined shape flags.
#define RA2_SPRITE_FLAGS(X) \
    X(SkipZero, 0) X(RawPixels, 1) X(MapSource, 2) X(MapTarget, 3) \
    X(Darken, 4) X(Blend25, 5) X(Blend50, 6) X(Blend75, 7) X(Warp, 8) \
    X(DepthTest, 9) X(DepthWrite, 10) X(ByteDepth, 11) X(DoubleShapeStep, 12) \
    X(Lighting, 13) X(WriteAlpha, 14) X(MultiplyAlpha, 15) X(BlendAlpha, 16) \
    X(ZeroAlpha, 17) X(NonzeroAlpha, 18) X(Tinted, 19) X(Compressed, 20) \
    X(SerialRows, 21) X(ReverseY, 22) X(RowLighting, 23) X(CompactDepth, 24) X(NoTintWarp, 25)

#define RA2_FLAG(name, shift) name = 1u << shift,
enum : std::uint32_t { RA2_SPRITE_FLAGS(RA2_FLAG) };
#undef RA2_FLAG

struct Style {
    std::uint32_t flags = 0;
    unsigned pixel_bytes = 0;
    const void* palette = nullptr;
    const unsigned char* remap = nullptr;
    const unsigned short* light = nullptr;
    unsigned levels = 1;
    unsigned mask = 0;
};

// Depth and light are independent ring buffers in units of 16-bit pixels.
// The first pixel is not necessarily at a row boundary after the map scrolls.
struct Ring {
    unsigned short* base = nullptr;
    unsigned size = 0;
    unsigned start = 0;
    unsigned stride = 0;
};

struct Draw {
    Style style;
    void* dst = nullptr;
    const void* src = nullptr;
    int width = 0, height = 0;
    int dst_stride = 0, src_stride = 0;
    int skip_left = 0, skip_top = 0;
    bool rle = false, backwards = false;
    Ring depth, light;
    int z = 0, fraction = 0, numerator = 1, denominator = 0, increment = 0;
    const void* shape = nullptr;
    int shape_stride = 0, shape_width = 0;
    int alpha = 0, warp = 0;
    unsigned tint = 0;
};

bool draw(const Draw& d);

} // namespace ra2::gpu::sprites
