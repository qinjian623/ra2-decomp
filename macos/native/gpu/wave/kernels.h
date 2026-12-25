// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "wave.h"

namespace ra2::gpu::wave {

#define WAVE_PARAMS \
    int mode, x0, x1, y0, y1, pitch, length, row0, offsetX, centerX, centerY; \
    int zStart, zStride, zSize, z, phase, sineSize, dx, dy, left, total; \
    Edge edges[6]; int shifts[13], strengths[13];
#define BLAST_PARAMS \
    int pitch, length, start, zStart, zStride, zSize, z, height;
#define FIELD_PARAMS \
    float first, last, base, residue, slope, slopeResidue, scale;
struct WaveParams { WAVE_PARAMS };
struct BlastParams { BLAST_PARAMS };
struct FieldParams { FIELD_PARAMS };
static_assert(sizeof(Edge) == 5 * sizeof(int));

#define WAVE_STRING_IMPL(...) #__VA_ARGS__
#define WAVE_STRING(...) WAVE_STRING_IMPL(__VA_ARGS__)
constexpr const char kernels[] =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    "struct Edge {int x, dx, dy, first, end;};\n"
    "struct WaveParams {" WAVE_STRING(WAVE_PARAMS) "};\n"
    "struct BlastParams {" WAVE_STRING(BLAST_PARAMS) "};\n"
    "struct FieldParams {" WAVE_STRING(FIELD_PARAMS) "};\n"
R"METAL(
// Preserve the mantissa lookup used by fastmath::sqrtf. A hardware sqrt
// can cross integer radii at different pixels, visibly changing the wave.
inline float wave_sqrt(uint squared, device const int* lut) {
    if (!squared) return 0.0f;
    const uint bits = as_type<uint>(float(squared));
    int e = int(bits >> 23) - 127;
    uint index = ((bits & 0x7fffffu) | (uint(e & 1) << 23)) >> 10;
    return as_type<float>(lut[index] + (((e >> 1) + 127) << 23));
}

// Rasterize_Line_Span advances on positive error. For a negative slope,
// signed division already rounds the required result toward positive infinity.
inline int edge_x(constant Edge* list, int first, int end, int y, int outside) {
    for (int i = first; i < end; ++i) {
        const Edge e = list[i];
        if (y >= e.first && y < e.end) {
            int n = (y - e.first) * e.dx;
            return e.x + (n > 0 ? (n + e.dy - 1) / e.dy : n / e.dy);
        }
    }
    return outside;
}

inline void wave_pixel(constant WaveParams& p, int x, int y,
                       device ushort* dst, device const ushort* depth,
                       device const short* sine, device const int* lut) {
    const int row = y - p.row0;
    const int localX = x - p.offsetX;
    if (localX < edge_x(p.edges, 0, p.left, row, 0x7fffffff) ||
        localX > edge_x(p.edges, p.left, p.total, row, -0x7fffffff)) return;
    const int relativeY = y - p.y0;
    int zi = (p.zStart + relativeY * p.zStride + x) % p.zSize;
    if (depth[zi] <= ushort(p.z - relativeY)) return;
    int index = y * p.pitch + x;
    if (index < 0 || index >= p.length) return;
    int sample = index;
    int mult = p.phase;
    if (p.mode != 2) {
        const int u = x - p.centerX, v = y - p.centerY;
        int r = int(wave_sqrt(uint(u * u + v * v), lut)) + p.phase;
        if (r < 0 || r >= p.sineSize) return;
        int amp = min(int(abs(int(sine[r]))), p.mode == 1 ? 9 : 12);
        sample += p.shifts[amp];
        if (sample < 0 || sample >= p.length) return;
        mult = p.strengths[amp];
    }
    ushort color = dst[sample];
    int red = (color >> 11) << 3, green = ((color >> 5) & 63) << 2, blue = (color & 31) << 3;
    if (p.mode == 0) {
        green += (green * mult) >> 8;
        blue += (blue * mult) >> 8;
    } else if (p.mode == 1) {
        red += (red * (mult / 2)) >> 8;
        blue += (blue * mult * 4) >> 8;
    } else {
        red += (mult * 64) >> 8;
        blue += (mult * 96) >> 8;
    }
    dst[index] = ushort(((min(red, 255) >> 3) << 11) |
                       ((min(green, 255) >> 2) << 5) | (min(blue, 255) >> 3));
}

kernel void ra2_wave_beam(constant WaveParams& p [[buffer(0)]],
                          constant uint* off [[buffer(1)]],
                          device uchar* dstBase [[buffer(2)]],
                          device const uchar* depthBase [[buffer(3)]],
                          device const uchar* sineBase [[buffer(4)]],
                          device const uchar* sqrtBase [[buffer(5)]],
                          uint2 pos [[thread_position_in_grid]]) {
    device ushort* dst = (device ushort*)(dstBase + off[0]);
    device const ushort* depth = (device const ushort*)(depthBase + off[1]);
    device const short* sine = (device const short*)(sineBase + off[2]);
    device const int* lut = (device const int*)(sqrtBase + off[3]);
    if (p.mode == 2) {
        wave_pixel(p, p.x0 + int(pos.x), p.y0 + int(pos.y), dst, depth, sine, lut);
        return;
    }
    // Every nonzero sample offset is one to three steps ahead of the
    // current pixel. One worker follows each independent ray so no input
    // is overwritten before it is sampled, even for the diagonal beams.
    int x = p.dx < 0 ? p.x1 : p.x0;
    int y = p.dy < 0 ? p.y1 : p.y0;
    const int width = p.x1 - p.x0 + 1;
    if (!p.dy) y += int(pos.x);
    else if (int(pos.x) < width) x = p.x0 + int(pos.x);
    else y += p.dy * (int(pos.x) - width + 1);
    while (x >= p.x0 && x <= p.x1 && y >= p.y0 && y <= p.y1) {
        wave_pixel(p, x, y, dst, depth, sine, lut);
        x += p.dx;
        y += p.dy;
    }
}

// Blast indices are generated from (0, height). The legacy LUT is in
// signed-short offsets and uses the surface's byte stride, intentionally
// sampling two screen rows per step. Each column reads only future rows.
kernel void ra2_wave_blast(constant BlastParams& p [[buffer(0)]],
                           constant uint* off [[buffer(1)]],
                           device uchar* dstBase [[buffer(2)]],
                           device const uchar* depthBase [[buffer(3)]],
                           device const uchar* fieldBase [[buffer(4)]],
                           device const uchar* tableBase [[buffer(5)]],
                           uint col [[thread_position_in_grid]]) {
    device ushort* dst = (device ushort*)(dstBase + off[0]);
    device const ushort* depth = (device const ushort*)(depthBase + off[1]);
    device const char* field = (device const char*)(fieldBase + off[2]);
    device const int* table = (device const int*)(tableBase + off[3]);
    for (int row = 0; row < p.height; ++row) {
        int code = field[512 * row + col];
        if (code <= 0) continue;
        int zi = (p.zStart + row * p.zStride + int(col)) % p.zSize;
        if (depth[zi] <= ushort(p.z - row)) continue;
        int at = p.start + row * p.pitch + int(col);
        int sample = at + table[code];
        if (sample >= 0 && sample < p.length) dst[at] = dst[sample];
    }
}

// The legacy phase is evaluated in double and then converted to float for
// the sine table lookup. Compensate for the low parts of slope and origin
// here so the selected integer table entries survive cancellation.
inline float wave_phase(float dist, constant FieldParams& p) {
    float product = dist * p.slope;
    float residual = fma(dist, p.slope, -product) + dist * p.slopeResidue;
    float sum = product + p.base;
    float part = sum - product;
    float err = (product - (sum - part)) + (p.base - part);
    return sum + (err + (residual + p.residue));
}

kernel void ra2_wave_field(constant FieldParams& p [[buffer(0)]],
                           constant uint* off [[buffer(1)]],
                           device uchar* dstBase [[buffer(2)]],
                           device const uchar* sqrtBase [[buffer(3)]],
                           device const uchar* sinBase [[buffer(4)]],
                           uint2 pos [[thread_position_in_grid]]) {
    device uchar* dst = dstBase + off[0];
    device const int* sqrtTable = (device const int*)(sqrtBase + off[1]);
    device const float* sinTable = (device const float*)(sinBase + off[2]);
    const int x = int(pos.x) - 256, y = int(pos.y) - 128;
    const float dist = wave_sqrt(uint(x * x + y * y * 4), sqrtTable);
    uint code = 255;
    if (pos.x && pos.y && dist >= p.first && dist <= p.last) {
        int scaled = int(wave_phase(dist, p) * p.scale);
        int index = (scaled / 2) % 8192;
        if (index < 0) index += 8192;
        if ((scaled & 1) && index < 8191) ++index;
        const float s = sinTable[index];
        int height = int((s * 3.5f + 3.0f) / (dist / 51.0f + 1.0f) + 0.5f);
        code = height == 0 ? 0 : uint(4 * height * height - height + 1);
    }
    dst[pos.y * 512 + pos.x] = uchar(code);
}
)METAL";
#undef WAVE_STRING
#undef WAVE_STRING_IMPL
#undef WAVE_PARAMS
#undef BLAST_PARAMS
#undef FIELD_PARAMS

} // namespace ra2::gpu::wave
