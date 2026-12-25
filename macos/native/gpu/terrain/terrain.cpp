// SPDX-License-Identifier: GPL-3.0-or-later
// TMP rasterization and the two scrolling tactical buffers.
#include "terrain.h"

namespace ra2::gpu::terrain {
namespace {

struct Layout {
    unsigned size, pitch, offset;
    explicit Layout(Ring r) : size(r.size), pitch(r.pitch), offset(r.offset) {}
};

struct TileArgs {
    Layout alpha, depth;
    unsigned pitch, source_pitch, levels, mode, clip_top;
    unsigned base_depth, fill_depth, fog_color, half_mask;
    unsigned rows[29]; // start and run length in the low bytes, TMP source index above
};

struct MaskArgs {
    Layout alpha;
    unsigned mode, pitch, mask_pitch;
};

struct PlaneArgs {
    Layout plane;
    unsigned width, value, split_rows, parity, output_pitch;
};

static_assert(sizeof(TileArgs) == 44 * 4 && sizeof(MaskArgs) == 6 * 4 && sizeof(PlaneArgs) == 8 * 4);

constexpr char shader[] = R"metal(
#include <metal_stdlib>
using namespace metal;

struct Ring {
    uint size, pitch, offset;
};

inline uint at_pixel(constant Ring& r, uint2 p) {
    uint i = r.offset + p.y * r.pitch + p.x;
    return i >= r.size ? i - r.size : i;
}

struct TileArgs {
    Ring alpha, depth;
    uint pitch, source_pitch, levels, mode, clip_top;
    uint base_depth, fill_depth, fog_color, half_mask;
    uint rows[29];
};

enum Shade : uint { Palette, Solid, EraseDepth, Stipple, Blend };

kernel void ra2_tmp_tile(
    constant TileArgs& t [[buffer(0)]], constant uint* off [[buffer(1)]],
    device ushort* color [[buffer(2)]], device const ushort* alpha [[buffer(3)]],
    device ushort* depth [[buffer(4)]], device const uchar* pixels [[buffer(5)]],
    device const uchar* heights [[buffer(6)]], device const ushort* palette [[buffer(7)]],
    device const ushort* light [[buffer(8)]], uint2 p [[thread_position_in_grid]])
{
    uint src;
    if (t.source_pitch != 0) {
        src = p.y * t.source_pitch + p.x;
        // The rectangular extension uses transparent zero. A diamond does not.
        if (!pixels[off[3] + src]) return;
    } else {
        uint row = t.rows[p.y];
        uint x = p.x - (row & 255);
        if (x >= ((row >> 8) & 255)) return;
        src = (row >> 16) + x;
        if (t.mode != Palette) {
            uint z = off[2] / 2 + at_pixel(t.depth, p);
            uint dst = off[0] / 2 + p.y * t.pitch + p.x;
            if (t.mode == Solid) color[dst] = ushort(t.fog_color);
            // In the CPU stipple loop RowSrcOffset stays on the first visible row.
            if (t.mode == Stipple && (((t.rows[0] >> 16) + t.clip_top + p.y + x) & 1))
                color[dst] = ushort(t.fog_color);
            if (t.mode == Blend && depth[z] > t.fill_depth)
                color[dst] = ushort(t.fog_color + ((color[dst] >> 1) & t.half_mask));
            depth[z] = ushort(t.fill_depth);
            return;
        }
    }
    if (t.depth.size) {
        uint z = off[2] / 2 + at_pixel(t.depth, p);
        ushort value = ushort(t.base_depth + heights[off[4] + src]);
        if (depth[z] < value) return; // equal depth is overwritten in draw order
        depth[z] = value;
    }
    uint a = alpha[off[1] / 2 + at_pixel(t.alpha, p)];
    if (a >= 256) return;
    uint index = pixels[off[3] + src] | light[off[6] / 2 + a];
    if (index < t.levels * 256)
        color[off[0] / 2 + p.y * t.pitch + p.x] = palette[off[5] / 2 + index];
}

struct MaskArgs {
    Ring alpha;
    uint mode, pitch, mask_pitch;
};
enum Mask : uint { Shroud, Fog, Brightness };

kernel void ra2_terrain_alpha(
    constant MaskArgs& m [[buffer(0)]], constant uint* off [[buffer(1)]],
    device ushort* alpha [[buffer(2)]], device const uchar* pixels [[buffer(3)]],
    device const uchar* table [[buffer(4)]], device const uchar* mask [[buffer(5)]],
    uint2 p [[thread_position_in_grid]])
{
    uint dst = off[0] / 2 + at_pixel(m.alpha, p);
    uint value = pixels[off[1] + p.y * m.pitch + p.x];
    if (m.mode == Shroud) {
        if (value != 0xfe) alpha[dst] = ushort(value);
    } else if (m.mode == Fog) {
        if (value <= 127) alpha[dst] = ushort(max(int(alpha[dst]) + int(value) - 127, 0));
    } else {
        if (m.mask_pitch && mask[off[3] + p.y * m.mask_pitch + p.x] == 32) return;
        if (alpha[dst] < 256) alpha[dst] = table[off[2] + value * 256 + alpha[dst]];
    }
}

struct PlaneArgs {
    Ring plane;
    uint width, value, split_rows, parity, output_pitch;
};

kernel void ra2_terrain_plane(
    constant PlaneArgs& t [[buffer(0)]], constant uint* off [[buffer(1)]],
    device ushort* data [[buffer(2)]], device ushort* output [[buffer(3)]],
    uint2 p [[thread_position_in_grid]])
{
    uint pos = off[0] / 2 + at_pixel(t.plane, p);
    if (t.output_pitch) {
        output[off[1] / 2 + p.y * t.output_pitch + p.x] = data[pos];
        return;
    }
    if (t.split_rows) {
        // Update splits at the end of the ring and calls Set on each part.
        // Set writes an unaligned first pixel, then pairs. With no complete
        // pair it leaves a single aligned trailing pixel unchanged.
        uint start = at_pixel(t.plane, uint2(0, p.y));
        uint count = min(t.width, t.plane.size - start);
        uint x = p.x;
        if (x >= count) { x -= count; count = t.width - count; start = 0; }
        uint lead = (t.parity + start) & 1;
        if (count == lead + 1 && x == lead) return;
    }
    data[pos] = ushort(t.value);
}
)metal";

bool fits(Ring r, unsigned width, unsigned height)
{
    return r.base && r.pitch && r.offset < r.size && width <= r.pitch &&
           height <= r.size / r.pitch && r.size <= 0x7fffffff;
}

Arg storage(Ring r, Access access)
{
    return {r.base, std::size_t(r.size) * 2, access};
}

// Do not read the cropped prefix again after the final visible row.
std::size_t span(unsigned width, unsigned height, unsigned pitch)
{
    return std::size_t(height - 1) * pitch + width;
}

} // namespace

bool draw(const Tile& t)
{
    if (!t.destination || t.width <= 0 || t.height <= 0 || unsigned(t.width) > t.pitch ||
        (t.use_depth && !fits(t.depth, t.width, t.height))) return false;
    const bool lit = t.shade == Shade::palette;
    if (lit && (!fits(t.alpha, t.width, t.height) || !t.pixels || !t.palette || !t.light ||
                (t.use_depth && !t.heights) || t.levels < 1 || t.levels > 256)) return false;
    if (!lit && (!t.use_depth || t.source_pitch != 0)) return false;

    TileArgs args{Layout(t.alpha), Layout(t.use_depth ? t.depth : Ring{}), t.pitch, unsigned(t.source_pitch),
                  unsigned(t.levels), unsigned(t.shade), t.clip_top,
                  t.base_depth, t.fill_depth, t.fog_color, t.half_mask, {}};
    std::size_t bytes = 900;
    if (t.source_pitch) {
        if (t.source_pitch < t.width) return false;
        bytes = span(t.width, t.height, t.source_pitch);
    } else {
        if (t.height > 29 || t.width > 60 || !t.starts || !t.lengths || !t.offsets) return false;
        for (int y = 0; y < t.height; ++y) {
            const unsigned first = t.starts[y * 60], length = t.lengths[y * 60];
            const unsigned src = t.offsets[y * 60];
            if (length && (first + length > unsigned(t.width) || src + length > 900)) return false;
            args.rows[y] = first | (length << 8) | (src << 16);
        }
    }
    return dispatch(Family::terrain, shader, "ra2_tmp_tile", t.width, t.height, &args, sizeof(args), {
        {t.destination, 2 * span(t.width, t.height, t.pitch), Access::read_write},
        lit ? storage(t.alpha, Access::read) : Arg{},
        t.use_depth ? storage(t.depth, Access::read_write) : Arg{},
        lit ? Arg{t.pixels, bytes} : Arg{},
        lit && t.use_depth ? Arg{t.heights, bytes} : Arg{},
        lit ? Arg{t.palette, std::size_t(t.levels) * 512} : Arg{},
        lit ? Arg{t.light, 512} : Arg{}
    });
}

bool apply_mask(Mask mode, Ring alpha, int width, int height, const unsigned char* pixels, int pitch,
                const unsigned char* brightness, const unsigned char* mask, int mask_pitch)
{
    if (width <= 0 || height <= 0 || pitch < width || !pixels || !fits(alpha, width, height) ||
        (mode == Mask::brightness && !brightness) || (mask_pitch && (!mask || mask_pitch < width)))
        return false;
    MaskArgs args{Layout(alpha), unsigned(mode), unsigned(pitch), unsigned(mask_pitch)};
    return dispatch(Family::terrain, shader, "ra2_terrain_alpha", width, height, &args, sizeof(args), {
        storage(alpha, Access::read_write), {pixels, span(width, height, pitch)},
        brightness ? Arg{brightness, 256 * 256} : Arg{},
        mask_pitch ? Arg{mask, span(width, height, mask_pitch)} : Arg{}
    });
}

bool clear(Ring plane, int width, int height, unsigned short value, bool split_rows)
{
    if (width <= 0 || height <= 0 || !fits(plane, width, height)) return false;
    PlaneArgs args{Layout(plane), unsigned(width), value, split_rows,
                   unsigned((reinterpret_cast<std::uintptr_t>(plane.base) / 2) & 1), 0};
    return dispatch(Family::terrain, shader, "ra2_terrain_plane", width, height, &args, sizeof(args),
                    {storage(plane, Access::read_write), {}});
}

bool clear_run(Ring plane, int size, unsigned short value)
{
    if (size <= 0 || !plane.base || plane.offset >= plane.size || unsigned(size) > plane.size - plane.offset)
        return false;
    plane.pitch = unsigned(size);
    return clear(plane, size, 1, value, true);
}

bool copy(Ring plane, int width, int height, unsigned short* dest, int byte_pitch)
{
    if (width <= 0 || height <= 0 || !dest || byte_pitch <= 0 || (byte_pitch & 1) ||
        width > byte_pitch / 2 || !fits(plane, width, height)) return false;
    // Copy_To treats the source as one flat run, even for a narrow rectangle.
    plane.pitch = unsigned(width);
    PlaneArgs args{Layout(plane), unsigned(width), 0, 0, 0, unsigned(byte_pitch / 2)};
    return dispatch(Family::terrain, shader, "ra2_terrain_plane", width, height, &args, sizeof(args), {
        storage(plane, Access::read), {dest, 2 * span(width, height, args.output_pitch), Access::read_write}
    });
}

} // namespace ra2::gpu::terrain
