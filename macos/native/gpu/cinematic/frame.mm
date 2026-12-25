// SPDX-License-Identifier: GPL-3.0-or-later
#include "frame.h"

namespace ra2::gpu::cinematic {
namespace {
constexpr char kernels[] = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct View {
    uint pitch, stride, width, height, columns, rows;
    uint x, y, visible_width, visible_height;
    uint indexed, rl, rr, gl, gr, bl, br;
};

kernel void cinematic_frame(constant View& p [[buffer(0)]], constant uint* off [[buffer(1)]],
                            device uchar* output [[buffer(2)]],
                            device const uchar* input [[buffer(3)]],
                            device const uchar* rgb [[buffer(4)]],
                            uint2 id [[thread_position_in_grid]]) {
    // Use the same center samples as movie_fit.h, even with asymmetric
    // cropping and odd dimensions. The decoder keeps the original frame.
    uint sx = ((id.x + p.x) * p.columns + p.columns/2) / p.width;
    uint sy = ((id.y + p.y) * p.rows + p.rows/2) / p.height;
    device const uchar* row = input + off[1] + sy*p.stride;
    device uchar* pixel = output + off[0] + id.y*p.pitch + 2*id.x;
    if (p.indexed) {
        uint index = off[2] + 3u*row[sx];
        uint value = ((uint(rgb[index]) >> p.rl) << p.rr)
                   | ((uint(rgb[index+1]) >> p.gl) << p.gr)
                   | ((uint(rgb[index+2]) >> p.bl) << p.br);
        pixel[0] = uchar(value);
        pixel[1] = uchar(value>>8);
    } else {
        // Both pitches and the destination offset may be odd.
        pixel[0] = row[2*sx];
        pixel[1] = row[2*sx+1];
    }
}
)MSL";
}

bool draw(void* dst, const void* src, View v, Palette palette)
{
    const auto bpp = palette.rgb ? 1 : 2;
    if (!dst || !src || v.columns <= 0 || v.rows <= 0 || v.x < 0 || v.y < 0 ||
        v.width <= 0 || v.height <= 0 || v.visible_width <= 0 || v.visible_height <= 0 ||
        v.visible_width > v.width-v.x || v.visible_height > v.height-v.y ||
        v.visible_width > v.pitch/2 || v.columns > v.stride/bpp ||
        std::uint64_t(v.width)*v.columns > UINT32_MAX || std::uint64_t(v.height)*v.rows > UINT32_MAX)
        return false;
    struct {
        View view;
        int indexed, rl, rr, gl, gr, bl, br;
    } p{v, palette.rgb != nullptr, palette.red_left, palette.red_right, palette.green_left,
        palette.green_right, palette.blue_left, palette.blue_right};
    static_assert(sizeof(p) == 17*4);
    const auto output = std::size_t(v.visible_height-1)*v.pitch + 2*v.visible_width;
    const auto input = std::size_t(v.rows-1)*v.stride + bpp*v.columns;
    return dispatch(Family::cinematic, kernels, "cinematic_frame", v.visible_width, v.visible_height,
                    &p, sizeof(p), {{dst, output, Access::write}, {src, input},
                                    {palette.rgb, palette.rgb ? 768u : 0u}});
}
} // namespace ra2::gpu::cinematic
