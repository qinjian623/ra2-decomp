// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sprites.h"

namespace ra2::gpu::sprites {

// Keep the CPU and MSL constant layouts identical without depending on a
// separately installed shader library. All strides are bytes except z and a.
#define RA2_SPRITE_PARAMS(U,I) \
    U flags, width, height, dstStride, srcStride, bpp, srcBpp, left, warp, mask, tint; \
    U zStart, zSize, zStride, aStart, aSize, aStride, shapeStride, shapeBytes; \
    I z, fraction, numerator, denominator, increment, alpha;
struct Params { RA2_SPRITE_PARAMS(std::uint32_t, std::int32_t) };
#define RA2_MSL_STRING_IMPL(...) #__VA_ARGS__
#define RA2_MSL_STRING(...) RA2_MSL_STRING_IMPL(__VA_ARGS__)
#define RA2_MSL_FLAG(name, bit) "constant uint " #name " = 1u << " #bit ";\n"

constexpr const char sprite_source[] =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    RA2_SPRITE_FLAGS(RA2_MSL_FLAG)
    "struct SpriteParams {" RA2_MSL_STRING(RA2_SPRITE_PARAMS(uint, int)) "};\n"
R"METAL(
inline uint load_color(device const uchar* at, uint bpp) {
    return uint(at[0]) | (bpp == 2 ? uint(at[1]) << 8 : 0u);
}

inline void store_color(device uchar* at, uint bpp, uint value) {
    at[0] = uchar(value);
    if (bpp == 2) at[1] = uchar(value >> 8);
}

// The old RGB565 routines expand channels by left shifting, blend using
// integer division by 256 and truncate back to five/six bits. Work directly
// on those bits to avoid rounding changes at either end of the range.
inline uint blend_rgb565(uint src, uint dst, uint opacity) {
    uint inv = 255 - opacity;
    uint a = opacity == 255 ? 256 : opacity;
    uint r = ((src >> 11) * a + (dst >> 11) * inv) >> 8;
    uint g = (((src >> 5) & 63) * a + ((dst >> 5) & 63) * inv) >> 8;
    uint b = ((src & 31) * a + (dst & 31) * inv) >> 8;
    return (r << 11) | (g << 5) | b;
}

kernel void ra2_sprite_blit(constant SpriteParams& p [[buffer(0)]],
                            constant uint* off [[buffer(1)]],
                            device uchar* dstBase [[buffer(2)]],
                            device const uchar* srcBase [[buffer(3)]],
                            device uchar* zBase [[buffer(4)]],
                            device uchar* aBase [[buffer(5)]],
                            device const uchar* paletteBase [[buffer(6)]],
                            device const uchar* remapBase [[buffer(7)]],
                            device const uchar* lightBase [[buffer(8)]],
                            device const uchar* shapeBase [[buffer(9)]],
                            device const uchar* rowsBase [[buffer(10)]],
                            uint2 pos [[thread_position_in_grid]]) {
    device uchar* dst = dstBase + off[0];
    device const uchar* src = srcBase + off[1];
    device ushort* depth = (device ushort*)(zBase + off[2]);
    device ushort* light = (device ushort*)(aBase + off[3]);
    device const uchar* palette = paletteBase + off[4];
    device const uchar* remap = remapBase + off[5];
    device const ushort* levels = (device const ushort*)(lightBase + off[6]);
    device const char* shape = (device const char*)(shapeBase + off[7]);
    device const uint* rows = (device const uint*)(rowsBase + off[8]);
    const uint f = p.flags;

    // One thread per raw pixel. Compressed rows can be parsed independently.
    // Warp reads up to three pixels ahead, so process its row left to right.
    // Aliased self-copies preserve the original traversal order as well.
    const bool serial = (f & SerialRows) != 0;
    const bool runs = f & (Compressed | CompactDepth);
    const bool wholeRow = serial || runs || (f & Warp);
    const uint yBegin = serial ? 0 : (wholeRow ? pos.x : pos.y);
    const uint yEnd = serial ? p.height : yBegin + 1;
    for (uint line = yBegin; line < yEnd; ++line) {
        const uint y = f & ReverseY ? p.height - 1 - line : line;
        int z = p.z;
        if (p.numerator != 0)
            z += ((p.fraction + int(y) * p.denominator) / p.numerator) * p.increment;
        const uint warp = (f & Warp) ? (p.warp ^ ((y & 1) * 3)) : 0;
        const uint zLine = p.zStart + y * p.zStride;
        const uint aLine = p.aStart + y * p.aStride;
        uint shapeIndex = y * p.shapeStride;
        uint cursor = 0, end = 0;
        int column = int(pos.x);
        int limit = column + 1;
        if (wholeRow) {
            column = 0;
            limit = int(p.width);
        }
        uint compactX = 0;
        if (runs) {
            cursor = (f & Compressed) ? rows[y] + 2 : y * p.srcStride;
            end = (f & Compressed) ? rows[y + 1] : cursor + p.left + p.width;
            column = -int(p.left);
        }
        while (column < limit) {
            uint color;
            const uint x = uint(column);
            if (runs) {
                if (cursor >= end) break;
                color = src[cursor++];
                if (!color) {
                    uint run = 1;
                    if (f & Compressed) {
                        if (cursor >= end) break;
                        run = src[cursor++];
                    } else {
                        // Compact voxel images usually need no run parser. The
                        // two packed-Z blitters still count nontransparent pixels.
                        while (cursor < end && run < 255 && src[cursor] == 0) {
                            ++cursor;
                            ++run;
                        }
                    }
                    // Skip_Leading_Pixels advances Z and A past a partially
                    // clipped run. Its signed Z-shape cursor starts afterwards.
                    if (column >= 0 && !(f & CompactDepth)) shapeIndex += run;
                    if (column < 0 && column + int(run) > 0) compactX = uint(column + int(run));
                    column += int(run);
                    continue;
                }
            } else {
                color = load_color(src + y * p.srcStride + x * p.srcBpp, p.srcBpp);
            }
            if (column++ < 0 || (!color && (f & SkipZero))) continue;

            if (f & DepthTest) {
                const uint zi = (zLine + ((f & CompactDepth) ? compactX++ : x)) % p.zSize;
                int test = z, written = z;
                if (p.shapeStride) {
                    if (shapeIndex >= p.shapeBytes) continue;
                    test -= int(shape[shapeIndex++]);
                    written = test;
                    if (f & DoubleShapeStep) {
                        if (shapeIndex >= p.shapeBytes) continue;
                        written = z - int(shape[shapeIndex++]);
                    }
                }
                if (test >= int(depth[zi])) continue;
                if (f & DepthWrite) depth[zi] = f & ByteDepth ? uchar(written) : ushort(written);
            }
            uint a = 0;
            if (f & (Lighting | WriteAlpha | BlendAlpha | ZeroAlpha | NonzeroAlpha)) {
                const uint ai = (aLine + ((f & RowLighting) ? 0 : x)) % p.aSize;
                if (f & WriteAlpha) {
                    int scale = (f & MultiplyAlpha) ? p.alpha : 1;
                    light[ai] = ushort(min(z + int(color) * scale, 255));
                    continue;
                }
                a = min(uint(light[ai]), 255u);
                if (((f & ZeroAlpha) && a != 0) || ((f & NonzeroAlpha) && a == 0)) continue;
            }
            device uchar* out = dst + y * p.dstStride + x * p.bpp;
            if (f & RawPixels) {
                store_color(out, p.bpp, color);
                continue;
            }
            if (f & Darken) {
                store_color(out, p.bpp, (load_color(out, p.bpp) >> 1) & p.mask);
                continue;
            }
            if (f & MapTarget) color = load_color(out, p.bpp);
            if (f & MapSource) color = remap[color];
            if (f & Lighting) color |= levels[a];
            uint pixel = load_color(palette + color * p.bpp, p.bpp) | p.tint;
            if (f & (Blend25 | Blend50 | Blend75 | BlendAlpha)) {
                const uint bg = load_color(out + warp * p.bpp, p.bpp);
                if (f & BlendAlpha) {
                    pixel = blend_rgb565(pixel, bg, a);
                } else if (f & Blend50) {
                    pixel = ((bg >> 1) & p.mask) + ((pixel >> 1) & p.mask);
                } else {
                    const uint s = (pixel >> 2) & p.mask;
                    const uint d = (bg >> 2) & p.mask;
                    pixel = (f & Blend25) ? d + 3 * s : 3 * d + s;
                }
            }
            store_color(out, p.bpp, pixel);
        }
    }
}
)METAL";
#undef RA2_MSL_FLAG
#undef RA2_MSL_STRING
#undef RA2_MSL_STRING_IMPL
#undef RA2_SPRITE_PARAMS
#undef RA2_SPRITE_FLAGS

} // namespace ra2::gpu::sprites
