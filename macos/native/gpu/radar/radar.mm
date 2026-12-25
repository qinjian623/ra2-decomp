// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#include "radar.h"
#include "metal_batch.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ra2::gpu::radar {
namespace {
constexpr char kernels[] = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Geometry {
    int cells_w, cells_h;
    float step_x, step_y, inv_area;
    uint rl, rr, gl, gr, bl, br;
    uint width, pitch;
};
struct Sample {
    float x, y;
    uint pixel, first, stride;
};
inline float coverage(float start, float step, int first, int last, int i) {
    if (last-first <= 1) return step;
    if (i == first) return float(first+1) - start;
    if (i == last-1) return (start+step) - float(i);
    return 1.0f;
}
inline uint rounded(float c) {
    // C++ adds 0.5 in double precision. A float addition may round up
    // before truncation, so split the integer and the fractional part.
    float base = floor(c);
    return min(255u, uint(base) + uint(c-base >= 0.5f));
}

kernel void radar_background(constant Geometry& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                             device uchar* dest [[buffer(2)]],
                             device const uchar* rgb [[buffer(3)]],
                             device const uchar* jobs [[buffer(4)]],
                             uint t [[thread_position_in_grid]]) {
    Sample s = reinterpret_cast<device const Sample*>(jobs+off[2])[t];
    int x0 = min(p.cells_w, int(s.x)), x1 = min(p.cells_w, int(s.x+p.step_x)+1);
    int y0 = min(p.cells_h, int(s.y)), y1 = min(p.cells_h, int(s.y+p.step_y)+1);
    float3 sum = 0.0f;
    for (int y = y0; y < y1; ++y) {
        float row = coverage(s.y, p.step_y, y0, y1, y);
        uint at = off[1] + s.first + uint(y-y0)*s.stride;
        for (int x = x0; x < x1; ++x, at += 3) {
            float weight = coverage(s.x, p.step_x, x0, x1, x) * row * p.inv_area;
            float3 color = float3(rgb[at], rgb[at+1], rgb[at+2]);
            // Clang emits FMADD for the three accumulators on Apple Silicon.
            sum = fma(color, float3(weight), sum);
        }
    }
    uint packed = ((rounded(sum.r)>>p.rl)<<p.rr) | ((rounded(sum.g)>>p.gl)<<p.gr)
                | ((rounded(sum.b)>>p.bl)<<p.br);
    uint x = s.pixel % p.width, y = s.pixel / p.width;
    reinterpret_cast<device ushort*>(dest+off[0]+y*p.pitch)[x] = ushort(packed);
}

kernel void radar_overlay(constant uint* p [[buffer(0)]], constant uint* off [[buffer(1)]],
                          device uchar* dest [[buffer(2)]], device const uchar* background [[buffer(3)]],
                          device const uchar* jobs [[buffer(4)]], uint t [[thread_position_in_grid]]) {
    uint2 job = reinterpret_cast<device const uint2*>(jobs+off[2])[t];
    uint x = job.x % p[0], y = job.x / p[0];
    uint value = job.y;
    if (value >= 0x10000u) {
        uint base = reinterpret_cast<device const ushort*>(background+off[1]+y*p[2])[x];
        value = value == 0x20000u ? ((base>>1) & p[3]) : base;
    }
    reinterpret_cast<device ushort*>(dest+off[0]+y*p[1])[x] = ushort(value);
}
)MSL";

static_assert(sizeof(Geometry) == 44 && sizeof(Sample) == 20 && sizeof(Pixel) == 8);

std::size_t bytes(int w, int h, int pitch)
{
    if (w <= 0 || h <= 0 || pitch < 2*w || (pitch & 1)) return 0;
    return std::size_t(pitch)*(h-1) + 2*w;
}

template<class T>
void update(std::vector<T>& jobs, std::vector<unsigned>& slots, unsigned index, T item)
{
    auto& slot = slots[index];
    if (slot) {
        jobs[slot-1] = item;
    } else {
        jobs.push_back(item);
        slot = unsigned(jobs.size());
    }
}
}

bool Background::add(int w, int h, Geometry g, Tile tile, const void* rgb)
{
    if (w <= 0 || h <= 0 || w > 140 || h > 108 || g.cells_w <= 0 || g.cells_h <= 0 ||
        g.cells_w > 65536 || g.cells_h > 65536 || !rgb ||
        tile.left < 0 || tile.top < 0 || tile.right > w || tile.bottom > h ||
        tile.left >= tile.right || tile.top >= tile.bottom ||
        !(tile.x >= 0 && tile.x <= g.cells_w && tile.y >= 0 && tile.y <= g.cells_h) ||
        !(g.step_x > 0 && g.step_x <= g.cells_w && g.step_y > 0 && g.step_y <= g.cells_h))
        return false;
    if (samples_.empty()) {
        width_ = w;
        height_ = h;
        geometry_ = g;
        slots_.resize(w*h);
    } else if (width_ != w || height_ != h || std::memcmp(&geometry_, &g, sizeof(g))) {
        return false;
    }

    // Preserve the exact running float sums from Compute_Background.
    float xs[141], ys[109];
    xs[tile.left] = tile.x;
    ys[tile.top] = tile.y;
    for (int x = tile.left; x < tile.right; ++x) xs[x+1] = xs[x]+g.step_x;
    for (int y = tile.top; y < tile.bottom; ++y) ys[y+1] = ys[y]+g.step_y;
    const int x0 = std::min(g.cells_w, int(tile.x)), x1 = std::min(g.cells_w, int(xs[tile.right])+1);
    const int y0 = std::min(g.cells_h, int(tile.y)), y1 = std::min(g.cells_h, int(ys[tile.bottom])+1);
    const unsigned stride = unsigned(x1-x0)*3;
    const auto length = std::size_t(y1-y0)*stride;
    if (length > 4*1024*1024 - colors_.size()) return false;
    const unsigned base = unsigned(colors_.size());
    colors_.resize(base+length);
    if (stride) {
        for (int y = y0; y < y1; ++y) {
            const auto* src = static_cast<const unsigned char*>(rgb) + (std::size_t(y)*g.cells_w+x0)*3;
            std::memcpy(colors_.data()+base+(y-y0)*stride, src, stride);
        }
    }
    samples_.reserve(std::max(samples_.capacity(), std::size_t(tile.right-tile.left)*(tile.bottom-tile.top)));
    for (int y = tile.top; y < tile.bottom; ++y) {
        const unsigned row = base + (std::min(g.cells_h, int(ys[y]))-y0)*stride;
        for (int x = tile.left; x < tile.right; ++x) {
            const unsigned first = row + 3u*(std::min(g.cells_w, int(xs[x]))-x0);
            const unsigned at = unsigned(y*w+x);
            update(samples_, slots_, at, Sample{xs[x], ys[y], at, first, stride});
        }
    }
    return true;
}

bool Background::draw(void* dst, int pitch) const
{
    const auto length = bytes(width_, height_, pitch);
    if (!length || !dst || empty()) return false;
    struct { Geometry geometry; int width, pitch; } p{geometry_, width_, pitch};
    return dispatch(Family::radar, kernels, "radar_background", unsigned(samples_.size()), 1, &p, sizeof(p),
                    {{dst, length, Access::write}, {colors_.empty() ? nullptr : colors_.data(), colors_.size()},
                     {samples_.data(), samples_.size()*sizeof(Sample)}});
}

// Only needed if a queued command cannot be encoded. The live verifier
// compares the kernel directly with the original Compute_Background loop.
void Background::replay(void* dst, int pitch) const
{
    const auto& g = geometry_;
    auto weight = [](float start, float step, int first, int last, int i) {
        if (last-first <= 1) return step;
        if (i == first) return float(first+1)-start;
        if (i == last-1) return (start+step)-float(i);
        return 1.0f;
    };
    for (const auto& s : samples_) {
        int x0 = std::min(g.cells_w, int(s.x)), x1 = std::min(g.cells_w, int(s.x+g.step_x)+1);
        int y0 = std::min(g.cells_h, int(s.y)), y1 = std::min(g.cells_h, int(s.y+g.step_y)+1);
        float sum[3]{};
        for (int y = y0; y < y1; ++y) {
            float row = weight(s.y, g.step_y, y0, y1, y);
            unsigned pos = s.first + (y-y0)*s.stride;
            for (int x = x0; x < x1; ++x, pos += 3) {
                float w = weight(s.x, g.step_x, x0, x1, x)*row*g.inv_area;
                for (unsigned k = 0; k < 3; ++k)
                    sum[k] = std::fma(float(colors_[pos+k]), w, sum[k]);
            }
        }
        auto channel = [&](int i, int left, int right) {
            return (std::min(255, int(sum[i]+0.5)) >> left) << right;
        };
        const auto& f = g.rgb;
        auto* out = static_cast<unsigned char*>(dst) + (s.pixel/width_)*pitch;
        reinterpret_cast<unsigned short*>(out)[s.pixel%width_] =
            channel(0,f.red_left,f.red_right) | channel(1,f.green_left,f.green_right) |
            channel(2,f.blue_left,f.blue_right);
    }
}

void Overlay::add(int x, int y, unsigned value)
{
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    if (slots_.empty()) slots_.resize(width_*height_);
    const auto id = unsigned(y*width_+x);
    update(pixels_, slots_, id, Pixel{id, value});
}

bool Overlay::draw(void* dst, int pitch, const void* src, int stride, unsigned half_mask) const
{
    const auto out = bytes(width_, height_, pitch), in = bytes(width_, height_, stride);
    if (!out || !in || !src || !dst || pixels_.empty()) return false;
    const unsigned p[]{unsigned(width_), unsigned(pitch), unsigned(stride), half_mask};
    return dispatch(Family::radar, kernels, "radar_overlay", unsigned(pixels_.size()), 1, p, sizeof(p),
                    {{dst, out, Access::write}, {src, in}, {pixels_.data(), pixels_.size()*sizeof(Pixel)}});
}
} // namespace ra2::gpu::radar
