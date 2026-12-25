// SPDX-License-Identifier: GPL-3.0-or-later
#include "particles.h"
#include <algorithm>
namespace ra2::gpu {
namespace {
constexpr char source[] = R"msl(
#include <metal_stdlib>
using namespace metal;
struct PointColor { uint x, y, color; };
kernel void scatterSparks(constant uint& pitch [[buffer(0)]], constant uint* offset [[buffer(1)]],
                          device uchar* dst [[buffer(2)]], const device uchar* list [[buffer(3)]],
                          uint i [[thread_position_in_grid]]) {
    auto v = reinterpret_cast<const device PointColor*>(list + offset[1])[i];
    reinterpret_cast<device ushort*>(dst + offset[0] + pitch * v.y)[v.x] = ushort(v.color);
}

kernel void shadeParticle(constant int* p [[buffer(0)]], constant uint* offset [[buffer(1)]],
                          device uchar* out [[buffer(2)]], const device uchar* light [[buffer(3)]],
                          const device uchar* depth [[buffer(4)]]) {
    int a = *reinterpret_cast<const device ushort*>(light + offset[1]);
    if (!a || p[0] >= int(*reinterpret_cast<const device ushort*>(depth + offset[2]))) return;
    int3 c(p[1], p[2], p[3]);
    if (a < 127) c = (c * a) >> 7;
    *reinterpret_cast<device ushort*>(out + offset[0]) = ushort(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
}

struct Ellipse {
    int stride, cx, cy, rx, ry, left, top, right, bottom, color;
};
inline void mark(device uchar* out, constant Ellipse& p, int x, int y) {
    x += p.cx;
    y += p.cy;
    if (x >= p.left && x < p.right && y >= p.top && y < p.bottom)
        reinterpret_cast<device ushort*>(out + p.stride * y)[x] = ushort(p.color);
}
inline void arc(device uchar* out, constant Ellipse& p, int x, int y) {
    mark(out,p,x,y); mark(out,p,-x,y); mark(out,p,x,-y); mark(out,p,-x,-y);
}
kernel void drawEllipse(constant Ellipse& p [[buffer(0)]], constant uint* offset [[buffer(1)]],
                        device uchar* pixels [[buffer(2)]]) {
    device uchar* out = pixels + offset[0];
    int xx = p.rx*p.rx, yy = p.ry*p.ry;
    int x=0, y=p.ry, a=0, b=2*p.ry*xx, error=xx/4-p.ry*xx;
    arc(out,p,x,y);
    for (int i=0; i<=p.rx; ++i) {
        error += yy + a;
        if (error >= 0) { b -= 2*xx; error -= b; --y; }
        a += 2*yy;
        ++x;
        if (a >= b) break;
        arc(out,p,x,y);
    }
    x=p.rx; y=0; a=2*p.rx*yy; b=0; error=yy/4-p.rx*yy;
    arc(out,p,x,y);
    for (int i=0; i<=p.ry; ++i) {
        error += xx + b;
        if (error >= 0) { a -= 2*yy; error -= a; --x; }
        b += 2*xx;
        ++y;
        if (b > a) break;
        arc(out,p,x,y);
    }
}

kernel void shadeCredits(constant uint* p [[buffer(0)]], constant uint* offset [[buffer(1)]],
                         device uchar* pixels [[buffer(2)]], uint2 id [[thread_position_in_grid]]) {
    uint y = id.y < 32 ? id.y : p[1] - (id.y - 32) - 1;
    uint a = 255u - min(256u - (id.y & 31u) * 8u, 255u);
    device ushort* out = reinterpret_cast<device ushort*>(pixels + offset[0] + p[0]*y) + id.x;
    uint3 masks(0xf800, 0x07e0, 0x1f);
    uint3 c = (((uint(*out) & masks) * a) >> 8) & masks;
    *out = ushort(c.r | c.g | c.b);
}
kernel void expandImage(constant uint* p [[buffer(0)]], constant uint* offset [[buffer(1)]],
                        device uchar* dst [[buffer(2)]], const device uchar* src [[buffer(3)]],
                        const device uchar* lookup [[buffer(4)]], uint2 id [[thread_position_in_grid]]) {
    uint y = p[3] ? p[3] - id.y - 1 : id.y;
    uint index = src[offset[1] + y * p[1] + id.x];
    uint value = reinterpret_cast<const device ushort*>(lookup + offset[2])[index];
    device uchar* out = dst + offset[0] + id.y * p[0];
    if (p[2] == 1) out[id.x] = uchar(value);
    else reinterpret_cast<device ushort*>(out)[id.x] = ushort(value);
}
)msl";
}

bool sparks(void* dst, int pitch, int height, std::vector<PointColor>& points)
{
    if (points.empty()) return true;
    if (!dst || pitch <= 0 || height <= 0 || points.size() > UINT32_MAX) return false;
    for (const auto& v : points) if (v.x >= unsigned(pitch/2) || v.y >= unsigned(height)) return false;
    // Two effects can touch the same pixel. Submit only the final color so no
    // two GPU threads race and the original order is retained on overlap.
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) {
        return a.y == b.y ? a.x < b.x : a.y < b.y;
    });
    size_t length = 0;
    for (const auto& v : points) {
        if (length && points[length-1].x == v.x && points[length-1].y == v.y) --length;
        points[length++] = v;
    }
    points.resize(length);
    return dispatch(Family::effects, source, "scatterSparks", unsigned(length), 1, &pitch, sizeof(pitch),
                    {{dst, size_t(height)*pitch, Access::write}, {points.data(), length*sizeof(PointColor)}});
}

bool particle(void* dst, const void* alpha, const void* depth, int z, int r, int g, int b)
{
    if (!dst || !alpha || !depth) return false;
    int p[] = {z,r,g,b};
    return dispatch(Family::effects, source, "shadeParticle", 1, 1, p, sizeof(p),
                    {{dst, 2, Access::write}, {alpha, 2}, {depth, 2}});
}

bool ellipse(void* dst, int pitch, int w, int h, int cx, int cy, int rx, int ry,
             int x, int y, int width, int height, unsigned color)
{
    if (!dst || w < 1 || h < 1 || rx < 1 || ry < 1 || rx > 1023 || ry > 1023 || pitch < w*2) return false;
    int p[] = {pitch, cx, cy, rx, ry, std::max(0,x), std::max(0,y), std::min(w,x+width), std::min(h,y+height), int(color)};
    return dispatch(Family::effects, source, "drawEllipse", 1, 1, p, sizeof(p),
                    {{dst, size_t(pitch)*h, Access::write}});
}

bool fade_credits(void* dst, int pitch, int w, int h)
{
    if (!dst || w < 1 || h < 64 || pitch < w * 2) return false;
    int p[] = {pitch, h};
    return dispatch(Family::effects, source, "shadeCredits", w, 64, p, sizeof(p),
                    {{dst, size_t(pitch)*h, Access::read_write}});
}

bool indexed(void* dst, int pitch, int bpp, int w, int h, const void* src, int stride,
             const unsigned short* palette, bool reverse)
{
    if (!dst || !src || !palette || w <= 0 || h <= 0 || (bpp != 1 && bpp != 2) ||
        pitch < w*bpp || stride < w) return false;
    int p[] = {pitch, stride, bpp, reverse ? h : 0};
    return dispatch(Family::surface, source, "expandImage", w, h, p, sizeof(p),
                    {{dst, size_t(pitch)*(h-1) + size_t(w*bpp), Access::write},
                     {src, size_t(stride)*(h-1) + size_t(w)}, {palette,512}});
}
}
