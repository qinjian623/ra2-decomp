// SPDX-License-Identifier: GPL-3.0-or-later
#include "lines.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <vector>

namespace ra2::gpu::lines {
namespace {

enum Mode : int { Glow, Multiply, Trail, Shaded, Antialias, Gradient, Mask };
struct Params {
    int dx, dy, major, sign_y, pitch, row0;
    int z, dz, sign_z, depth_first, depth_pitch, depth_size;
    int alpha_first, alpha_pitch, alpha_size;
    Format format;
    Mode mode;
    RGB color{}, end_color{};
    int factor = 0, flags = 0, write = 0;
};
static_assert(sizeof(Params) == 31 * 4);

constexpr char shader[] = R"metal(
#include <metal_stdlib>
using namespace metal;

enum Mode : int { Glow, Multiply, Trail, Shaded, Antialias, Gradient, Mask };
struct Params {
    int dx, dy, major, sign_y, pitch, row0;
    int z, dz, sign_z, depth_first, depth_pitch, depth_size;
    int alpha_first, alpha_pitch, alpha_size;
    int rl, rr, gl, gr, bl, br;
    int mode, r, g, b, r2, g2, b2;
    int factor, flags, write;
};

// Closed form of the engine's strict "delta > 0" Bresenham update. Exact
// half-way cases stay on the old row. The major axis may itself be depth.
inline int advance(uint i, uint minor, uint major) {
    if (!minor) return 0;
    if (minor == major) return int(i);
    return int((2u * i * minor + major - 1u) / (2u * major));
}

inline int2 position_at(uint i, constant Params& p) {
    return int2(advance(i, p.dx, p.major), advance(i, p.dy, p.major));
}

inline int ring(int first, int pitch, int size, int x, int y) {
    int i = first + y * pitch + x;
    return i < 0 ? i + size : (i >= size ? i - size : i);
}

inline int3 unpack_color(ushort raw, constant Params& p) {
    return int3((raw >> p.rr) << p.rl, (raw >> p.gr) << p.gl, (raw >> p.br) << p.bl) & 255;
}

inline ushort pack_color(int3 rgb, constant Params& p) {
    // Trail and shaded lines deliberately do not clamp individual channels.
    return ushort(((rgb.r >> p.rl) << p.rr) | ((rgb.g >> p.gl) << p.gr) | ((rgb.b >> p.bl) << p.br));
}

inline int3 brighten(int3 rgb) {
    int full = int(rgb.r >= 255) + int(rgb.g >= 255) + int(rgb.b >= 255);
    if (full == 1 || full == 2) {
        int3 high = max(rgb - 255, int3(0));
        int excess = (high.r + high.g + high.b) >> (full == 1 ? 1 : 0);
        rgb = select(rgb, rgb + excess, rgb < 255);
    }
    return min(rgb, int3(255));
}

inline ushort aa_color(int3 color, ushort old, int coverage, uint weights, constant Params& p) {
    int3 prior = unpack_color(old, p);
    int3 mixed = (coverage * (color * int(weights & 65535u) + prior * int(weights >> 16))) >> 15;
    bool3 use = bool3((p.flags & 1) != 0, (p.flags & 2) != 0, (p.flags & 4) != 0);
    return pack_color(min(select(prior, mixed, use), int3(255)), p);
}

kernel void ra2_effect_line(
    constant Params& p [[buffer(0)]], constant uint* off [[buffer(1)]],
    device ushort* dst [[buffer(2)]], device const ushort* alpha [[buffer(3)]],
    device ushort* depth [[buffer(4)]], device const uint* table [[buffer(5)]],
    uint i [[thread_position_in_grid]])
{
    dst += off[0] / 2 + p.row0;
    alpha += off[1] / 2;
    depth += off[2] / 2;
    table += off[3] / 4;
    int3 source(p.r, p.g, p.b);
    if (p.mode == Antialias) {
        bool horizontal = p.dx > p.dy;
        bool steep_z = p.dz > p.major;
        int step = min(p.dx, p.dy) * 256 / p.major;
        int progress = int(i) * step;
        int minor = max(progress - 1, 0) / 256;
        int weight = 256 - (progress - minor * 256);
        int x = horizontal ? int(i) : minor;
        int y = (horizontal ? minor : int(i)) * p.sign_y;
        int zi = ring(p.depth_first, p.depth_pitch, p.depth_size, x, y);
        int ai = ring(p.alpha_first, p.alpha_pitch, p.alpha_size, x, y);
        ushort z = ushort(p.z - y + p.sign_z * (steep_z ? int(i) : advance(i, p.dz, p.major)));
        if (z >= depth[zi] || !alpha[ai]) return;
        // The horizontal branch starts with the other row's color. Its
        // depth-major variant advances color twice, but alpha/depth once.
        int here = y * p.pitch + x * (horizontal && steep_z ? 2 : 1);
        int next = here + (horizontal ? p.sign_y * p.pitch : 1);
        ushort a = dst[horizontal ? next : here], b = dst[horizontal ? here : next];
        dst[here] = aa_color(source, a, alpha[ai], table[weight], p);
        dst[next] = aa_color(source, b, alpha[ai], table[256 - weight], p);
        if (p.write) depth[zi] = z;
        return;
    }
    int2 xy = position_at(i, p);
    int x = xy.x, y = xy.y * p.sign_y;
    int pixel = y * p.pitch + x;
    if (p.mode == Gradient) {
        float t = as_type<float>(table[i]);
        // arm64 RGBClass::Lerp contracts the first product with the sum.
        float3 mixed = fma(float3(source), float3(1.0f - t), float3(p.r2, p.g2, p.b2) * t);
        dst[pixel] = pack_color(int3(clamp(mixed, 0.0f, 255.0f)), p);
        return;
    }
    // The multiply routine steps its coverage pointer only on a row change.
    int v = p.mode == Glow ? 0 : alpha[ring(p.alpha_first, p.alpha_pitch, p.alpha_size,
                                           p.mode == Multiply ? 0 : x, y)];
    if (p.mode == Mask) {
        if ((p.flags & (1 << (i & 15))) && ((v == 0) == bool(p.write)))
            dst[pixel] = ushort(p.factor);
        return;
    }
    if ((p.mode == Trail || p.mode == Shaded) && !v) return;

    // With Z as the longest axis, several steps may revisit one pixel.
    // Only the first thread owns it, applying every sample in order.
    bool repeats = p.dz > max(p.dx, p.dy);
    if (repeats && i && all(position_at(i - 1, p) == xy)) return;
    int zi = ring(p.depth_first, p.depth_pitch, p.depth_size, x, y);
    ushort old = dst[pixel], stored = depth[zi];
    do {
        ushort z = ushort(p.z - y + p.sign_z * advance(i, p.dz, p.major));
        if (z < stored) {
            int3 c = unpack_color(old, p);
            if (p.mode == Glow)
                old = pack_color(min(c + ((c * p.factor) >> 8), int3(255)), p);
            else if (p.mode == Multiply)
                old = pack_color(brighten(c + ((source * v) >> 7)), p);
            else if (p.mode == Trail)
                old = pack_color(((((c * p.factor) >> 8) + source) * v) >> 7, p);
            else
                old = v == 127 ? ushort(p.factor) : pack_color((source * v) >> 7, p);
            if (p.write) stored = z;
        }
        ++i;
    } while (repeats && i < uint(p.major) && all(position_at(i, p) == xy));
    dst[pixel] = old;
    if (p.write) depth[zi] = stored;
}
)metal";

using terrain::Ring;

bool valid(const Ring& r, unsigned dx, unsigned dy)
{
    return r.base && dx < r.pitch && dy < r.size / r.pitch &&
           r.offset < r.size && r.size <= 0x3fffffff;
}

bool encode(const Line& s, Mode mode, RGB rgb, int factor, int flags, bool write,
            Arg table = {}, RGB end = {})
{
    const bool need_alpha = mode != Glow && mode != Gradient;
    const bool need_depth = mode != Gradient && mode != Mask;
    if (!s.start || s.byte_pitch < 2 || (s.byte_pitch & 1) || s.dx < 0 || s.dx > 32767 ||
        s.dy < -32767 || s.dy > 32767 || s.dz < -65535 || s.dz > 65535) return false;

    int dy = std::abs(s.dy), dz = std::abs(s.dz);
    int major = std::max(s.dx, dy);
    int width = s.dx + 1, rows = dy + 1;
    int pitch = s.byte_pitch / 2;
    int n = major;
    if (mode == Antialias) {
        if (!major) return false;
        if (s.dx > dy) {
            ++rows;
            if (dz > major) n = (n + 1) / 2;
        } else {
            ++width;
        }
    } else if (mode == Gradient || mode == Mask) {
        n += mode == Gradient || !s.dx || !dy;
    } else {
        n = major = std::max(major, dz);
        if (!n) return true;
    }
    if (width > pitch || (need_alpha && !valid(s.alpha, s.dx, dy)) ||
        (need_depth && !valid(s.depth, s.dx, dy))) return false;
    int row0 = s.dy < 0 ? (rows - 1) * pitch : 0;
    auto* first = static_cast<unsigned short*>(s.start) - row0;
    auto bytes = (std::size_t(rows - 1) * pitch + width) * 2;
    Params p{s.dx, dy, major, s.dy < 0 ? -1 : 1, pitch, row0,
             s.z, dz, s.dz < 0 ? -1 : 1, int(s.depth.offset), int(s.depth.pitch), int(s.depth.size),
             int(s.alpha.offset), int(s.alpha.pitch), int(s.alpha.size), s.format,
             mode, rgb, end, factor, flags, write};
    return dispatch(Family::effects, shader, "ra2_effect_line", n, 1, &p, sizeof(p), {
        {first, bytes, Access::read_write},
        need_alpha ? Arg{s.alpha.base, 2ull * s.alpha.size} : Arg{},
        need_depth ? Arg{s.depth.base, 2ull * s.depth.size, write ? Access::read_write : Access::read} : Arg{},
        table
    });
}

} // namespace

bool glow(const Line& s, int strength, bool write)
{
    return encode(s, Glow, {}, strength, 0, write);
}

bool multiply(const Line& s, RGB color)
{
    return encode(s, Multiply, color, 0, 0, false);
}

bool trail(const Line& s, RGB color, int inverse_alpha)
{
    return encode(s, Trail, color, inverse_alpha, 0, false);
}

bool shade(const Line& s, unsigned color, bool write)
{
    auto f = s.format;
    auto channel = [color](int left, int right) { return int(((color >> right) << left) & 255); };
    RGB rgb{channel(f.rl, f.rr), channel(f.gl, f.gr), channel(f.bl, f.br)};
    return encode(s, Shaded, rgb, int(color), 0, write);
}

bool antialias(const Line& s, RGB color, bool write, int channels, float intensity, const int* table)
{
    if (!(intensity >= 0.0f && intensity <= 1.0f)) return false;
    // The original scales a 0..256 index in double precision and truncates.
    std::array<unsigned, 257> weights;
    for (int i = 0; i <= 256; ++i) {
        int k = int(i * double(intensity));
        weights[i] = unsigned(table[k]) | (unsigned(table[256 - k]) << 16);
    }
    return encode(s, Antialias, color, 0, channels, write, {weights.data(), sizeof(weights)});
}

bool gradient(const Line& s, RGB first, RGB last, float& step, float& position)
{
    if (s.dx < 0 || s.dx > 32767 || s.dy < -32767 || s.dy > 32767) return false;
    // Preserve the repeated float additions and the caller-visible phase at
    // both reversals. Interpolation and RGB packing run in the shader.
    float delta = step, t = position;
    std::vector<float> phase(std::max(s.dx, std::abs(s.dy)) + 1);
    for (float& v : phase) {
        v = t;
        t += delta;
        if (t < 0.0f && delta < 0.0f) { t = 0.0f; delta = -delta; }
        else if (t > 1.0f && delta > 0.0f) { t = 1.0f; delta = -delta; }
    }
    bool ok = encode(s, Gradient, first, 0, 0, false, {phase.data(), phase.size() * sizeof(float)}, last);
    if (ok && !verifying()) { position = t; step = delta; }
    return ok;
}

bool mask(const Line& s, unsigned color, bool on_zero, const bool* pattern, int offset, int step)
{
    int bits = 0;
    for (int i = 0; i < 16; ++i)
        if (!pattern || pattern[(offset + i * step) & 15]) bits |= 1 << i;
    return encode(s, Mask, {}, int(color), bits, on_zero);
}

} // namespace ra2::gpu::lines
