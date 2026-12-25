// SPDX-License-Identifier: GPL-3.0-or-later
#include "surface_ops.h"
#include <algorithm>
#include <cstdlib>

namespace ra2::gpu {
namespace {
constexpr char source[] = R"msl(
#include <metal_stdlib>
using namespace metal;

struct Masks { uint red, green, blue; };
inline ushort blend(uint prev, uint color, uint alpha, Masks m) {
    const uint3 masks(m.red, m.green, m.blue);
    uint3 v = (((color & masks) * alpha + (prev & masks) * (255u - alpha)) >> 8) & masks;
    return ushort(v.x | v.y | v.z);
}
struct Paint { uint pitch, bpp, color, alpha; Masks masks; };
kernel void paintRect(constant Paint& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device uchar* dest [[buffer(2)]], uint2 id [[thread_position_in_grid]]) {
    device uchar* pixel = dest + off[0] + id.y * p.pitch + id.x * p.bpp;
    if (p.bpp == 1) { *pixel = uchar(p.color); return; }
    device ushort* out = reinterpret_cast<device ushort*>(pixel);
    if (p.alpha == 256) { *out = ushort(p.color); return; }
    *out = blend(*out, p.color, p.alpha, p.masks);
}

struct Copy {
    uint dstPitch, srcPitch, sw, sh, left, top, dw, dh, sl, sr, dl, dr;
};
kernel void copy565Rect(constant Copy& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                        device uchar* dst [[buffer(2)]], const device uchar* src [[buffer(3)]],
                        uint2 id [[thread_position_in_grid]]) {
    uint x = (id.x + p.left) * p.sw / p.dw;
    uint y = (id.y + p.top) * p.sh / p.dh;
    uint color = reinterpret_cast<const device ushort*>(src + off[1] + y * p.srcPitch)[x];
    if (color >= p.sl && color <= p.sr) return;
    device ushort* out = reinterpret_cast<device ushort*>(dst + off[0] + id.y * p.dstPitch) + id.x;
    if (p.dr < p.dl || (*out >= p.dl && *out <= p.dr)) *out = ushort(color);
}

struct Line { int pitch, bpp, dx, dy, color, mask, phase, step, alpha; Masks masks; };
kernel void paintLine(constant Line& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device uchar* dst [[buffer(2)]], uint t [[thread_position_in_grid]]) {
    if (!(p.mask & (1 << ((p.phase + int(t) * p.step) & 15)))) return;
    int dy = abs(p.dy);
    int major = max(p.dx, dy);
    // The CPU Bresenham step uses a strict >0 error test. Exact half-pixels
    // therefore round down. Diagonals omit their final pixel.
    int b = major ? (2 * int(t) * min(p.dx, dy) + major - 1) / (2 * major) : 0;
    int x = p.dx >= dy ? int(t) : b;
    int y = p.dx >= dy ? b : int(t);
    if (p.dy < 0) y = dy - y;
    device uchar* out = dst + off[0] + p.pitch * y + x * p.bpp;
    if (p.bpp == 1) *out = uchar(p.color);
    else {
        device ushort* px = reinterpret_cast<device ushort*>(out);
        *px = p.alpha < 0 ? ushort(p.color) : blend(*px, uint(p.color), uint(p.alpha), p.masks);
    }
}

struct Panel { uint pitch, op, width, height, a, b; Masks masks; };
kernel void shadePanel(constant Panel& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                       device uchar* dst [[buffer(2)]], uint2 id [[thread_position_in_grid]]) {
    device ushort* out = reinterpret_cast<device ushort*>(dst + off[0] + id.y * p.pitch) + id.x;
    if (p.op == 0) {
        uint q = p.height / 4;
        bool fade = id.y < q || (q && id.y >= 3 * q);
        *out = fade ? blend(*out, p.a, (255 * (id.x + 1)) / p.width, p.masks) : ushort(p.a);
    } else if (id.x < p.a || id.y < p.b) {
        uint halfMask = ((p.masks.red >> 1) & p.masks.red) |
                        ((p.masks.green >> 1) & p.masks.green) | (p.masks.blue >> 1);
        *out = ushort((*out >> 1) & halfMask);
    }
}

struct Tile { uint pitch, stride, width, height, left, top; };
kernel void tileImage(constant Tile& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device uchar* dst [[buffer(2)]], const device uchar* image [[buffer(3)]],
                      uint2 id [[thread_position_in_grid]]) {
    device ushort* out = reinterpret_cast<device ushort*>(dst + off[0] + id.y * p.pitch);
    uint x = (id.x + p.left) % p.width;
    uint y = (id.y + p.top) % p.height;
    out[id.x] = reinterpret_cast<const device ushort*>(image + off[1] + y * p.stride)[x];
}

kernel void maskImage(constant uint* p [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device uchar* dst [[buffer(2)]], const device uchar* image [[buffer(3)]],
                      const device uchar* mask [[buffer(4)]], const device uchar* palette [[buffer(5)]],
                      uint2 id [[thread_position_in_grid]]) {
    uint i = id.x + id.y * p[1];
    uint alpha = mask[off[2] + i];
    if (alpha) {
        device ushort* out = reinterpret_cast<device ushort*>(dst + off[0] + id.y * p[0]) + id.x;
        uint color = p[2] ? reinterpret_cast<const device ushort*>(palette + off[3])[image[off[1] + i]]
                          : reinterpret_cast<const device ushort*>(image + off[1])[i];
        *out = blend(*out, color, alpha, Masks{p[3],p[4],p[5]});
    }
}

kernel void drawSpot(constant uint* p [[buffer(0)]], constant uint* off [[buffer(1)]],
                     device uchar* dst [[buffer(2)]], const device uchar* mask [[buffer(3)]],
                     uint2 id [[thread_position_in_grid]]) {
    uint alpha = mask[off[1] + id.y * 256 + id.x];
    if (!alpha) return;
    device ushort* out = reinterpret_cast<device ushort*>(dst + off[0] + id.y * p[0]) + id.x;
    uint pixel = *out;
    uint3 channels((pixel >> 11) << 3, ((pixel >> 5) & 63u) << 2, (pixel & 31u) << 3);
    if (p[1] & 1u) channels = (channels * (256u - alpha)) >> 8;
    else {
        uint3 scale = select(uint3(256u + alpha), uint3(256), (p[1] & uint3(2,4,8)) != uint3(0));
        channels = min(uint3(255), (channels * scale) >> 8);
    }
    *out = ushort(((channels.x >> 3) << 11) | ((channels.y >> 2) << 5) | (channels.z >> 3));
}

struct Font { uint pitch, color, stride, skip; };
kernel void drawGlyph(constant Font& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                      device uchar* dest [[buffer(2)]], const device uchar* bits [[buffer(3)]],
                      uint2 id [[thread_position_in_grid]]) {
    uint b = id.x + p.skip;
    if (bits[off[1] + id.y * p.stride + b / 8] & (128u >> (b & 7)))
        reinterpret_cast<device ushort*>(dest + off[0] + id.y * p.pitch)[id.x] = ushort(p.color);
}

struct Spot { int rings, color; };
kernel void spotMask(constant Spot& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                     device uchar* dst [[buffer(2)]], const device uchar* extents [[buffer(3)]],
                     uint2 id [[thread_position_in_grid]]) {
    uint value = 0;
    if (id.x < 255) {
        uint delta = abs(int(id.x) - 128);
        for (int i = p.rings - 1; i >= 0; --i) {
            if (delta < extents[off[1] + i * 128 + id.y]) {
                value = min(255, p.color + i * 4);
                break;
            }
        }
    }
    dst[off[0] + id.y * 256 + id.x] = uchar(value);
}

kernel void whiteFlash(constant uint* p [[buffer(0)]], constant uint* off [[buffer(1)]],
                       device uchar* dst [[buffer(2)]], uint2 id [[thread_position_in_grid]]) {
    device ushort* out = reinterpret_cast<device ushort*>(dst + off[0] + p[0] * id.y) + id.x;
    uint px = *out;
    uint3 rgb(px >> 11, (px >> 5) & 63u, px & 31u);
    rgb += ((uint3(31,63,31) - rgb) * p[1]) >> 8;
    *out = ushort((rgb.r << 11) | (rgb.g << 5) | rgb.b);
}
)msl";

size_t span(int pitch, int w, int h, int bpp)
{
    if ((bpp != 1 && bpp != 2) || w < 1 || h < 1 || pitch <= 0 || w > pitch / bpp) return 0;
    return size_t(h - 1) * pitch + size_t(w) * bpp;
}
}

bool fill(void* dst, int pitch, int bpp, int w, int h, unsigned color, unsigned alpha, Masks masks)
{
    const auto bytes = span(pitch, w, h, bpp);
    if (!bytes || !dst || alpha > 256) return false;
    unsigned p[] = {unsigned(pitch), unsigned(bpp), color, alpha,
                    unsigned(masks.red), unsigned(masks.green), unsigned(masks.blue)};
    return dispatch(Family::surface, source, "paintRect", w, h, p, sizeof(p),
                    {{dst, bytes, alpha == 256 ? Access::write : Access::read_write}});
}

bool copy565(void* dst, int pitch, int w, int h, const void* src, int source_pitch,
             int source_w, int source_h, unsigned left, unsigned top, unsigned dest_w,
             unsigned dest_h, bool self, Key source_key, Key dest_key)
{
    const auto target = span(pitch, w, h, 2);
    const auto input = span(source_pitch, source_w, source_h, 2);
    if (!target || !input || !dst || !src || left >= dest_w || top >= dest_h ||
        unsigned(w) > dest_w - left || unsigned(h) > dest_h - top ||
        (left + w - 1) > UINT32_MAX / unsigned(source_w) ||
        (top + h - 1) > UINT32_MAX / unsigned(source_h)) return false;
    unsigned p[] = {unsigned(pitch), unsigned(source_pitch), unsigned(source_w), unsigned(source_h),
                    left, top, dest_w, dest_h, source_key.low, source_key.high, dest_key.low, dest_key.high};
    return dispatch(Family::surface, source, "copy565Rect", w, h, p, sizeof(p),
                    {{dst, target, Access::read_write}, {src, input, self ? Access::snapshot : Access::read}});
}

bool line(void* dst, int pitch, int bpp, int dx, int dy, unsigned color,
          const bool* pattern, int phase, int increment, int blend, Masks masks)
{
    if (!dst || dx < 0 || dx > 16384 || dy < -16384 || dy > 16384 || (bpp == 1 && !dy && pattern))
        return false;
    auto bytes = span(pitch, dx + 1, std::abs(dy) + 1, bpp);
    if (!bytes) return false;
    int mask = 0xffff;
    if (pattern) {
        mask = 0;
        for (int i = 0; i < 16; ++i) if (pattern[i]) mask |= 1 << i;
    }
    int p[] = {pitch, bpp, dx, dy, int(color), mask, phase, increment, blend, masks.red, masks.green, masks.blue};
    int steps = std::max(dx, std::abs(dy)) + (!dx || !dy);
    return dispatch(Family::surface, source, "paintLine", steps, 1, p, sizeof(p),
                    {{dst, bytes, Access::write}});
}

bool glyph(void* dst, int pitch, int w, int h, unsigned color,
           const unsigned char* bits, int bit_pitch, int skip)
{
    const auto target = span(pitch, w, h, 2);
    if (!target || !dst || !bits || skip < 0 || bit_pitch <= 0 || (skip + w + 7) / 8 > bit_pitch) return false;
    unsigned p[] = {unsigned(pitch), color, unsigned(bit_pitch), unsigned(skip)};
    return dispatch(Family::text, source, "drawGlyph", w, h, p, sizeof(p),
                    {{dst, target, Access::write}, {bits, size_t(h - 1) * bit_pitch + (skip + w + 7) / 8}});
}

bool spotlight(void* dst, int radius, int color, bool gradient)
{
    if (!dst || radius < 0 || radius > 127) return false;
    int rings = gradient ? (radius + 1) / 2 : 1;
    // The engine projects a 256x256 midpoint circle onto even rows only.
    // Retain its integer edge rule and send spans for all concentric rings.
    unsigned char edges[64 * 128]{};
    for (int i = 0; i < rings; ++i) {
        auto put = [&](int x, int y) {
            if (y < 0 || y >= 255 || (y & 1)) return;
            auto& current = edges[128 * i + y / 2];
            current = std::max(current, static_cast<unsigned char>(x + 1));
        };
        int x = radius - i * 2, y = 0, delta = 3 - 2 * x;
        do {
            put(x, 128 + y); put(y, 128 + x);
            put(x, 128 - y); put(y, 128 - x);
            if (delta < 0) delta += (4 * y) + 6;
            else { delta += 4 * (y - x) + 10; --x; }
            ++y;
        } while (x >= y);
    }
    int p[] = {rings, color};
    return dispatch(Family::effects, source, "spotMask", 256, 128, p, sizeof(p),
                    {{dst, 256 * 128, Access::write}, {edges, size_t(rings * 128)}});
}

bool gradient(void* dst, int pitch, int w, int h, unsigned color, int length, Masks masks)
{
    auto bytes = span(pitch, w, h, 2);
    if (!dst || !bytes || length < w) return false;
    int p[] = {pitch, 0, length, h, int(color), 0, masks.red, masks.green, masks.blue};
    return dispatch(Family::surface, source, "shadePanel", w, h, p, sizeof(p),
                    {{dst, bytes, Access::read_write}});
}
bool bevel(void* dst, int pitch, int w, int h, int left, int top, Masks masks)
{
    auto bytes = span(pitch, w, h, 2);
    if (!dst || !bytes || left < 0 || top < 0 || left > w || top > h) return false;
    int p[] = {pitch, 1, w, h, left, top, masks.red, masks.green, masks.blue};
    return dispatch(Family::surface, source, "shadePanel", w, h, p, sizeof(p),
                    {{dst, bytes, Access::read_write}});
}
bool tiled(void* dst, int pitch, int w, int h, const void* src, int source_pitch, int sw, int sh, int x, int y)
{
    auto bytes = span(pitch, w, h, 2);
    auto sourceBytes = span(source_pitch, sw, sh, 2);
    if (!src || !dst || !bytes || !sourceBytes || x < 0 || y < 0) return false;
    int p[] = {pitch, source_pitch, sw, sh, x, y};
    return dispatch(Family::surface, source, "tileImage", w, h, p, sizeof(p),
                    {{dst, bytes, Access::write}, {src, sourceBytes}});
}
bool masked(void* dst, int pitch, int w, int h, const void* src, int stride, const unsigned char* mask,
            const unsigned short* palette, Masks masks)
{
    auto bytes = span(pitch, w, h, 2);
    auto size = span(stride, w, h, 1);
    if (!dst || !src || !mask || !bytes || !size) return false;
    int p[] = {pitch, stride, palette ? 1 : 0, masks.red, masks.green, masks.blue};
    return dispatch(Family::surface, source, "maskImage", w, h, p, sizeof(p),
                    {{dst, bytes, Access::read_write}, {src, size * (palette ? 1 : 2)},
                     {mask, size}, {palette, palette ? size_t(512) : 0}});
}
bool light_mask(void* dst, int pitch, int w, int h, const void* mask, unsigned flags)
{
    auto bytes = span(pitch, w, h, 2);
    auto size = span(256, w, h, 1);
    if (!dst || !mask || !bytes || !size) return false;
    unsigned p[] = {unsigned(pitch), flags};
    return dispatch(Family::effects, source, "drawSpot", w, h, p, sizeof(p),
                    {{dst, bytes, Access::read_write}, {mask, size}});
}

bool whiteout(void* dst, int pitch, int w, int h, unsigned alpha)
{
    const auto bytes = span(pitch, w, h, 2);
    if (!bytes || !dst || alpha > 255) return false;
    unsigned p[] = {unsigned(pitch), alpha};
    return dispatch(Family::effects, source, "whiteFlash", w, h, p, sizeof(p),
                    {{dst, bytes, Access::read_write}});
}
} // namespace ra2::gpu
