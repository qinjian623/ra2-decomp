// SPDX-License-Identifier: GPL-3.0-or-later
#include "sprites.h"
#include "shader.h"
#include "metal_batch.h"

#include <cstddef>
#include <vector>

namespace ra2::gpu::sprites {
namespace {

using Byte = unsigned char;

std::size_t span(unsigned stride, unsigned height, unsigned width) {
    return std::size_t(height - 1) * stride + width;
}

bool valid(const Ring& ring, const Params& p) {
    return ring.base && ring.start < ring.size && p.width <= ring.stride &&
           std::size_t(ring.stride) * p.height <= ring.size;
}

unsigned row_size(const Byte* row) {
    // SHP row sizes include their two-byte length; the next row can be odd.
    return unsigned(row[0]) | (unsigned(row[1]) << 8);
}

bool index_rows(const Byte*& data, int skip, unsigned height, Arg& rows, Arg& pixels) {
    // Index compressed rows only. Runs, clipping, palette and pixel writes
    // stay on the GPU. dispatch copies this small temporary table on submit.
    thread_local std::vector<std::uint32_t> positions;
    for (int y = 0; y < skip; ++y) {
        const unsigned length = row_size(data);
        if (length < 2) return false;
        data += length;
    }
    positions.resize(height + 1);
    positions[0] = 0;
    for (unsigned y = 0; y < height; ++y) {
        const unsigned length = row_size(data + positions[y]);
        if (length < 2 || length > UINT32_MAX - positions[y]) return false;
        positions[y + 1] = positions[y] + length;
    }
    rows = {positions.data(), positions.size() * sizeof(positions[0])};
    pixels = {data, positions.back()};
    return true;
}

} // namespace

bool draw(const Draw& d) {
    const Style& s = d.style;
    if (!active() || d.width <= 0 || d.height <= 0 || !d.src || !d.dst ||
        (s.pixel_bytes != 1 && s.pixel_bytes != 2) || d.dst_stride <= 0 || d.src_stride <= 0)
        return false;

    Params p{};
    p.flags = s.flags;
    if (d.tint && (s.flags & NoTintWarp)) p.flags &= ~Warp;
    p.width = d.width;
    p.height = d.height;
    p.bpp = s.pixel_bytes;
    p.srcBpp = (s.flags & RawPixels) ? p.bpp : 1;
    p.dstStride = d.dst_stride;
    p.srcStride = d.src_stride;
    p.warp = d.warp ^ ((d.skip_top & 1) ? 3 : 0);
    p.mask = s.mask;
    p.tint = (s.flags & Tinted) ? d.tint : 0;
    p.alpha = d.alpha;
    p.z = d.z;
    p.fraction = d.fraction;
    p.numerator = d.shape ? 0 : d.numerator;
    p.denominator = d.denominator;
    p.increment = d.increment;

    Arg dst{}, src{}, depth{}, alpha{}, palette{}, remap{}, light{}, shape{}, rows{};
    if (s.flags & DepthTest) {
        if (!valid(d.depth, p)) return false;
        p.zStart = d.depth.start;
        p.zSize = d.depth.size;
        p.zStride = d.depth.stride;
        depth = {d.depth.base, p.zSize * sizeof(unsigned short),
                 (s.flags & DepthWrite) ? Access::read_write : Access::read};
        if (d.shape) {
            if (d.shape_stride < d.width) return false;
            p.shapeStride = d.shape_stride;
            const unsigned shape_width = (s.flags & DoubleShapeStep) && d.shape_width >= 2 * d.width
                                       ? 2 * p.width : p.width;
            p.shapeBytes = span(p.shapeStride, p.height, shape_width);
            shape = {d.shape, p.shapeBytes};
        }
    }
    if (s.flags & (Lighting | WriteAlpha | BlendAlpha | ZeroAlpha | NonzeroAlpha)) {
        if (!valid(d.light, p)) return false;
        p.aStart = d.light.start;
        p.aSize = d.light.size;
        p.aStride = d.light.stride;
        alpha = {d.light.base, p.aSize * sizeof(unsigned short),
                 (s.flags & WriteAlpha) ? Access::read_write : Access::read};
    }
    if (!(s.flags & (RawPixels | Darken | WriteAlpha))) {
        if (!s.palette || !s.levels || s.levels > 256) return false;
        palette = {s.palette, 256u * s.levels * p.bpp};
        if (s.flags & Lighting) {
            if (!s.light) return false;
            light = {s.light, 256 * sizeof(unsigned short)};
        }
        if (s.flags & MapSource) {
            if (!s.remap) return false;
            remap = {s.remap, 256};
        }
    }

    const auto* input = static_cast<const Byte*>(d.src);
    if (d.rle) {
        p.flags |= Compressed;
        p.left = d.skip_left;
        if (!index_rows(input, d.skip_top, p.height, rows, src)) return false;
    } else {
        if (std::size_t(d.skip_left + p.width) * p.srcBpp > p.srcStride) return false;
        if (p.flags & CompactDepth) p.left = d.skip_left;
        input += std::size_t(d.skip_top) * p.srcStride + (d.skip_left - p.left) * p.srcBpp;
        src = {input, span(p.srcStride, p.height, (p.left + p.width) * p.srcBpp)};
    }

    if (!(s.flags & WriteAlpha)) {
        if (std::size_t(p.width) * p.bpp > p.dstStride) return false;
        unsigned tail = 0;
        if (p.flags & Warp) {
            tail = (p.warp ^ ((p.height & 1) ? 0 : 3)) * p.bpp;
            if ((p.width + 3) * p.bpp > p.dstStride) p.flags |= SerialRows;
        }
        dst = {d.dst, span(p.dstStride, p.height, p.width * p.bpp + tail), Access::read_write};
        const auto a = reinterpret_cast<std::uintptr_t>(dst.data);
        const auto b = reinterpret_cast<std::uintptr_t>(src.data);
        if (a < b + src.bytes && b < a + dst.bytes) {
            if (!(s.flags & RawPixels)) return false;
            // A plain blit is memmove. The transparent legacy mover iterates
            // through each row forwards even on a rightward, overlapping copy.
            if (d.backwards && (s.flags & SkipZero) && a > b && a - b < p.width * p.bpp)
                p.flags |= SerialRows | ReverseY;
            else
                src.access = Access::snapshot;
        }
    }

    const bool serial = p.flags & SerialRows;
    const bool lines = p.flags & (Compressed | Warp | CompactDepth);
    return dispatch(Family::sprites, sprite_source, "ra2_sprite_blit",
                    serial ? 1 : (lines ? p.height : p.width), serial || lines ? 1 : p.height,
                    &p, sizeof(p), {dst, src, depth, alpha, palette, remap, light, shape, rows});
}

} // namespace ra2::gpu::sprites
