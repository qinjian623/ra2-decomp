// SPDX-License-Identifier: GPL-3.0-or-later
// Contains geometry derived from src/polygon.cpp. EA's additional terms apply (COPYING.md).
#include "wave.h"
#include "kernels.h"
#include "metal_batch.h"

#include <algorithm>
#include <cmath>
#include <cstring>

extern "C" {
extern int sqrt_tab[];
extern float sin_tab[];
}

namespace ra2::gpu::wave {
namespace {
constexpr auto family = Family::effects;
constexpr std::size_t sqrt_size = 16384 * sizeof(int);
constexpr std::size_t sine_size = 8192 * sizeof(float);

bool valid(const Target& t) {
    return t.pixels && t.depth && t.width > 0 && t.height > 0 && t.pitch >= t.width &&
           t.depth_stride > 0 && t.depth_count >= t.depth_stride &&
           t.depth_origin >= 0 && t.depth_origin < t.depth_count;
}

int z_offset(const Target& t, int x, int y) {
    int n = (t.depth_origin + x + y * t.depth_stride) % t.depth_count;
    return n < 0 ? n + t.depth_count : n;
}
} // namespace

bool outline(Outline& out, const Point* v, int count) {
    if (!v || count < 3 || count > 6) return false;
    out = {};
    int top = 0, bottom = 0;
    out.min_x = out.max_x = v[0].x;
    for (int i = 1; i < count; ++i) {
        if (v[i].y < v[top].y) top = i;
        if (v[i].y > v[bottom].y) bottom = i;
        out.min_x = std::min(out.min_x, v[i].x);
        out.max_x = std::max(out.max_x, v[i].x);
    }
    const int y = v[top].y;
    if (y == v[bottom].y) return true;

    // Keep only the original polygon's edge setup on the CPU. The GPU
    // evaluates its integer scanline spans without a per-row allocation.
    int right = top, left = top;
    while (v[(right + 1) % count].y == y) right = (right + 1) % count;
    while (v[(left + count - 1) % count].y == y) left = (left + count - 1) % count;
    const bool skip = v[left].x == v[right].x;
    bool reverse = v[left].x > v[right].x;
    if (skip) {
        const auto& r = v[(right + 1) % count];
        const auto& l = v[(left + count - 1) % count];
        reverse = (r.x - v[left].x) * (l.y - y) < (l.x - v[left].x) * (r.y - y);
    }
    if (reverse) std::swap(left, right);
    out.base_y = y + skip;
    out.count = v[bottom].y - out.base_y;
    if (out.count <= 0) return true;

    auto chain = [&](int i, int direction, int inset) {
        int row = 0;
        bool omit = skip;
        while (i != bottom) {
            const int j = (i + count + direction) % count;
            const int dy = v[j].y - v[i].y;
            if (dy > omit) {
                if (out.total >= 6) return false;
                const int first = row - omit;
                row = first + dy;
                out.edges[out.total++] = {v[i].x - inset, v[j].x - v[i].x, dy, first, row};
            }
            i = j;
            omit = false;
        }
        return row >= out.count;
    };
    if (!chain(left, reverse ? 1 : -1, 0)) return false;
    out.left = out.total;
    return chain(right, reverse ? -1 : 1, 1);
}

bool paint(const Target& t, const Outline& shape, const Beam& b) {
    if (!active() || !valid(t)) return false;
    if (shape.count <= 0) return true;
    const bool laser = b.mode == Mode::laser;
    if (!laser && (!b.sine || b.sine_length <= 0 || !b.strengths || !b.shifts)) return false;

    WaveParams p{};
    p.mode = int(b.mode);
    p.row0 = b.y_offset + b.tactical_y + shape.base_y;
    const int end = std::min(p.row0 + shape.count - 1, b.clip_y + b.clip_h);
    if (end < p.row0) return true;
    // The original wrapped and contiguous loops use different clip margins.
    int first = t.depth_origin + (p.row0 - b.tactical_y) * t.depth_stride;
    if (first >= t.depth_count) first -= t.depth_count;
    const bool contiguous = first + t.width + (end - p.row0 + 1) * t.depth_stride < t.depth_count;
    const int margin = contiguous ? (laser ? 0 : 3) : 2;
    p.x0 = std::max({0, b.clip_x + margin, shape.min_x + b.x_offset});
    p.x1 = std::min({t.width, b.clip_x + b.clip_w - margin, shape.max_x + b.x_offset});
    p.y0 = std::max({0, b.clip_y + margin, p.row0});
    p.y1 = std::min({t.height - 1, b.clip_y + b.clip_h - margin, end});
    if (p.x1 < p.x0 || p.y1 < p.y0) return true;
    p.offsetX = b.x_offset;
    p.centerX = b.center_x;
    p.centerY = b.center_y;
    p.pitch = t.pitch;
    p.length = t.height * t.pitch;
    p.zStart = z_offset(t, 0, p.y0 - b.tactical_y);
    p.zStride = t.depth_stride;
    p.zSize = t.depth_count;
    // In the wrapped laser loop depth is decremented only on visible rows.
    p.z = t.scroll - b.z_height - 2 - (laser && !contiguous ? p.row0 : p.y0);
    p.phase = b.phase;
    p.left = shape.left;
    p.total = shape.total;
    std::memcpy(p.edges, shape.edges, sizeof(p.edges));

    unsigned width = p.x1 - p.x0 + 1, height = p.y1 - p.y0 + 1;
    Arg sine{}, roots{};
    if (!laser) {
        p.sineSize = b.sine_length;
        std::memcpy(p.shifts, b.shifts, sizeof(p.shifts));
        std::memcpy(p.strengths, b.strengths, sizeof(p.strengths));
        p.dy = p.shifts[2] > 1 ? 1 : (p.shifts[2] < -1 ? -1 : 0);
        p.dx = p.shifts[2] - p.dy * p.pitch;
        if (p.dx < -1 || p.dx > 1 || (!p.dx && !p.dy)) return false;
        width = !p.dy ? height : (!p.dx ? width : width + height - 1);
        height = 1;
        sine = {b.sine, sizeof(short) * p.sineSize};
        roots = {sqrt_tab, sqrt_size};
    }
    return dispatch(family, kernels, "ra2_wave_beam", width, height, &p, sizeof(p), {
        {t.pixels, sizeof(unsigned short) * p.length, Access::read_write},
        {t.depth, sizeof(unsigned short) * p.zSize}, sine, roots});
}

bool blast(const Target& t, const Blast& b) {
    if (!active() || !valid(t) || !b.indices || !b.lut || b.color_x < 0 || b.color_y < 0 ||
        b.width <= 0 || b.height <= 0 || b.width > 512 || b.height > 256 ||
        b.color_x + b.width > t.width || b.color_y + b.height > t.height) return false;
    const BlastParams p{t.pitch, t.pitch * t.height, b.color_y * t.pitch + b.color_x,
                        z_offset(t, b.depth_x, b.depth_y), t.depth_stride, t.depth_count, b.depth, b.height};
    return dispatch(family, kernels, "ra2_wave_blast", b.width, 1, &p, sizeof(p), {
        {t.pixels, sizeof(unsigned short) * p.length, Access::read_write},
        {t.depth, sizeof(unsigned short) * p.zSize},
        {b.indices, std::size_t(b.height - 1) * 512 + b.width}, {b.lut, 128 * sizeof(int)}});
}

bool displacement(void* data, int frame, double phase_speed, double first, double last) {
    if (!active() || !data) return false;
    const double base = (38.0 - frame * phase_speed) * 0.11;
    // fastmath returns float radii, but the game compares them to double
    // cutoffs. Round inward on either side to keep the comparisons exact.
    FieldParams p{float(first), float(last), float(base), float(base - float(base)),
                  0.11f, float(0.11 - 0.11f), float(8192.0 / 3.14159265358979323846)};
    if (p.first < first) p.first = std::nextafter(p.first, INFINITY);
    if (p.last > last) p.last = std::nextafter(p.last, -INFINITY);
    return dispatch(family, kernels, "ra2_wave_field", 512, 256, &p, sizeof(p), {
        {data, 512 * 256, Access::write}, {sqrt_tab, sqrt_size}, {sin_tab, sine_size}});
}

} // namespace ra2::gpu::wave
