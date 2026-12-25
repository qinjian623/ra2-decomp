// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#pragma once
namespace ra2::gpu::voxel {
constexpr char kernels[] = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct Layer {
    int start, step_x, step_y;
    uint nx, ny, nz, flags, offsets, spans;
    uint x[4], y[4], z[4];
    int mask_x, mask_y;
    uint mask_w, mask_h, mask_stride, mask_bpp;
    uint left, top;
};
struct Rect { uint x, y, pitch, clear_z; };

kernel void vxl_clear(constant Rect& r [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device uchar* color [[buffer(2)]], device uchar* depth [[buffer(3)]],
                      uint2 gid [[thread_position_in_grid]]) {
    uint at = r.x + gid.x + (r.y + gid.y) * 256;
    color[off[0] + at] = 0;
    if (r.clear_z) depth[off[1] + at] = 0;
}

kernel void vxl_cache(constant Rect& r [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device const uchar* color [[buffer(2)]], device uchar* cache [[buffer(3)]],
                      uint2 gid [[thread_position_in_grid]]) {
    uint at = r.x + gid.x + (r.y + gid.y) * 256;
    cache[off[1] + gid.x + gid.y*r.pitch] = color[off[0] + at];
}

// VXL has byte-aligned tables, often following an odd-sized span stream.
inline uint column(constant Layer& l, device const uchar* data, uint x, uint y) {
    int index = l.start + int(x)*l.step_x + int(y)*l.step_y;
    device const uchar* p = data + l.offsets + 4*index;
    return uint(p[0]) | (uint(p[1])<<8) | (uint(p[2])<<16) | (uint(p[3])<<24);
}

inline uint packed(constant Layer& l, uint i, uint mul = 1) {
    return (l.x[i]*mul & 65535u) | ((l.y[i]*mul)<<16);
}

inline uchar shade(constant Layer& l, device const uchar* src,
                   device const uchar* palette, device const uchar* normals) {
    if ((l.flags & 12u) != 4u) return src[0];
    return palette[uint(normals[src[1]])*256u + src[0]];
}

inline uint unmasked(constant Layer& l, device const uchar* mask, uint x, uint y) {
    if (x >= l.mask_w || y >= l.mask_h) return 1;
    uint offset = y*l.mask_stride + x*l.mask_bpp;
    return mask[offset] == 0 && (l.mask_bpp == 1 || mask[offset+1] == 0);
}

// One thread per VXL column. The high 24 bits sort in the legacy y/x/run
// order: even a 255x255x255 volume fits. Index zero can overwrite a pixel,
// so the empty value is represented by a zero rank rather than zero color.
kernel void vxl_project(constant Layer& l [[buffer(0)]], constant uint* off [[buffer(1)]],
                        device const uchar* model [[buffer(2)]],
                        device const uchar* palette [[buffer(3)]],
                        device const uchar* normals [[buffer(4)]],
                        device const uchar* mask [[buffer(5)]],
                        device atomic_uint* ranks [[buffer(6)]],
                        device const uchar* deltas [[buffer(7)]],
                        uint2 gid [[thread_position_in_grid]]) {
    uint pos = column(l, model + off[0], gid.x, gid.y);
    if (pos == 0xffffffffu) return;
    ranks += off[4] / 4;
    uint ordinal = gid.y*l.nx + gid.x;
    if (l.flags == 16u) {
        uint x = ((l.x[0] + gid.x*l.x[1] + gid.y*l.x[2]) >> 8) & 255u;
        uint y = ((l.y[0] + gid.x*l.y[1] + gid.y*l.y[2]) >> 8) & 255u;
        uint at = x + (y<<8);
        uint sx = ushort(l.mask_x + int(x)), sy = ushort(l.mask_y + int(y));
        uint key = (ordinal+1)<<8;
        for (uint i = 0; i < 2 && at+i < 65536; ++i) {
            uint value = unmasked(l, mask + off[3], sx+i, sy);
            atomic_fetch_max_explicit(ranks+at+i, key | value, memory_order_relaxed);
        }
        return;
    }

    // Preserve the original packed add, including X carry into Y. A skip
    // uses a pair of independent 16-bit products before that packed add.
    uint pixel = packed(l, 0) + gid.x*packed(l, 1) + gid.y*packed(l, 2);
    const bool reverse = (l.flags & 1u) != 0;
    const uint step = (l.flags & 8u) ? 1u : 2u;
    device const uchar* data = model + off[0] + l.spans;
    uint z = 0;
    while (z < l.nz) {
        uint count = data[reverse ? pos : pos+1];
        uint run = reverse ? pos-count*step-2 : pos;
        uint skip = data[run];
        uint delta = (l.flags & 32u) ? reinterpret_cast<device const uint*>(deltas+off[5])[skip]
                                    : packed(l, 3, skip);
        if (!reverse) pixel += delta;
        for (uint i = 0; i < count; ++i) {
            uint k = reverse ? count-1-i : i;
            uchar value = shade(l, data+run+2+k*step, palette+off[1], normals+off[2]);
            uint at = ((pixel>>8) & 255u) | ((pixel>>16) & 0xff00u);
            uint key = ((ordinal*l.nz + z + i + 1) << 8) | uint(value);
            atomic_fetch_max_explicit(ranks+at, key, memory_order_relaxed);
            pixel += packed(l, 3);
        }
        if (reverse) pixel += delta;
        z += skip+count;
        pos = reverse ? run-1 : run+3+count*step;
    }
}

kernel void vxl_resolve(constant Layer& l [[buffer(0)]], constant uint* off [[buffer(1)]],
                        device atomic_uint* ranks [[buffer(2)]], device uchar* color [[buffer(3)]],
                        uint2 gid [[thread_position_in_grid]]) {
    uint at = l.left + gid.x + (l.top + gid.y)*256;
    uint packed = atomic_exchange_explicit(ranks+off[0]/4+at, 0u, memory_order_relaxed);
    if (packed) color[off[1]+at] = uchar(packed);
}

// A Z test reads one byte but writes two adjacent pixels, including the
// neighbor's Z even when it was larger. Process a scanline per thread, in
// original traversal order. Clipped columns cannot affect that scanline.
kernel void vxl_depth(constant Layer& l [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device const uchar* model [[buffer(2)]],
                      device const uchar* palette [[buffer(3)]],
                      device const uchar* normals [[buffer(4)]],
                      device uchar* color [[buffer(5)]], device uchar* depth [[buffer(6)]],
                      uint gid [[thread_position_in_grid]]) {
    model += off[0]; color += off[3]; depth += off[4];
    device const uchar* data = model + l.spans;
    const bool reverse = (l.flags & 1u) != 0;
    const uint step = (l.flags & 8u) ? 1u : 2u;
    const bool serial = l.left == 256; // A pair can straddle two scanlines.
    const int row = int(gid+l.top);
    const int dz = int(short(l.y[3])) * int(l.nz-1);
    for (uint y = 0; y < l.ny; ++y) {
        for (uint x = 0; x < l.nx; ++x) {
            int base = int(l.y[0]) + int(x)*short(l.y[1]) + int(y)*short(l.y[2]);
            if (!serial && (row*256 > base + max(0,dz) || row*256+255 < base + min(0,dz)))
                continue;
            uint pos = column(l, model, x, y);
            if (pos == 0xffffffffu) continue;
            uint px = l.x[0] + x*l.x[1] + y*l.x[2];
            uint pz = l.z[0] + x*l.z[1] + y*l.z[2];
            uint z = 0;
            while (z < l.nz) {
                uint count = data[reverse ? pos : pos+1];
                uint run = reverse ? pos-count*step-2 : pos;
                uint skip = data[run];
                if (!reverse) z += skip;
                for (uint i = 0; i < count; ++i) {
                    uint py = ((uint(base)+(z+i)*l.y[3])>>8) & 255u;
                    if (!serial && py != uint(row)) continue;
                    uint at = (py<<8) | (((px+(z+i)*l.x[3])>>8) & 255u);
                    uchar d = uchar((pz+(z+i)*l.z[3])>>8);
                    if (d <= depth[at]) continue;
                    uint k = reverse ? count-1-i : i;
                    uchar value = shade(l, data+run+2+k*step, palette+off[1], normals+off[2]);
                    depth[at] = d;
                    color[at] = value;
                    if (at < 65535) {
                        depth[at+1] = d;
                        color[at+1] = value;
                    }
                }
                z += count + (reverse ? skip : 0);
                pos = reverse ? run-1 : run+3+count*step;
            }
        }
    }
}
)MSL";
} // namespace ra2::gpu::voxel
