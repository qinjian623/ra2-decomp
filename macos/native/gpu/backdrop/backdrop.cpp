// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "backdrop.h"
#include "surface.h"

namespace ra2::gpu::backdrop {
namespace {
constexpr char shader[] = R"metal(
#include <metal_stdlib>
using namespace metal;

struct Panel {
    int pitch, w, h, sw, sh, fw, fh, rim;
};

// Match fit_menu_panel's signed integer divisions, including positions
// outside the fitted interior. The rim itself is never stretched.
inline int coordinate(int n, int target, int original, int fitted, int rim) {
    if (n < rim) return n;
    if (n >= target - rim) return original - (target - n);
    return rim + (n - (target - fitted) / 2) * (original - 2 * rim) / fitted;
}

kernel void ra2_fit_menu_panel(
    constant Panel& p [[buffer(0)]], constant uint* off [[buffer(1)]],
    device ushort* dst [[buffer(2)]], device const ushort* src [[buffer(3)]],
    uint2 pos [[thread_position_in_grid]])
{
    int x = int(pos.x), y = int(pos.y);
    int u = coordinate(x, p.w, p.sw, p.fw, p.rim);
    int v = coordinate(y, p.h, p.sh, p.fh, p.rim);
    bool inside_x = x >= p.rim && x < p.w - p.rim;
    bool inside_y = y >= p.rim && y < p.h - p.rim;
    int cx = p.sw / 2, cy = p.sh / 2;
    if (inside_x && (u < p.rim || u >= p.sw - p.rim)) {
        int edge = u < p.rim ? p.rim : p.sw - p.rim - 1;
        if (inside_y) v = cy + (v - cy) * (edge - cx) / (u - cx);
        u = edge;
    } else if (inside_y && (v < p.rim || v >= p.sh - p.rim)) {
        int edge = v < p.rim ? p.rim : p.sh - p.rim - 1;
        if (inside_x) u = cx + (u - cx) * (edge - cy) / (v - cy);
        v = edge;
    }
    dst[off[0] / 2 + y * p.pitch + x] = src[off[1] / 2 + v * p.sw + u];
}
)metal";
}

bool scale(Surface& out, Surface& source, const Rect& panel, int fw, int fh, int rim)
{
    // The temporary BSurface fill and SHP draw are already queued. Read the
    // packed source directly and honor the destination's pitch and origin.
    DrawLock draw;
    auto* dst = out.Lock(panel.Top_Left());
    if (!dst) return false;
    auto* src = source.Lock();
    const int w = panel.Width, h = panel.Height, pitch = out.Stride() / 2;
    const int sw = source.Get_Width(), sh = source.Get_Height();
    int p[] = {pitch, w, h, sw, sh, fw, fh, rim};
    bool ok = src && pitch >= w &&
        dispatch(Family::surface, shader, "ra2_fit_menu_panel", w, h, p, sizeof(p),
                 {{dst, (std::size_t(h - 1) * pitch + w) * 2, Access::write},
                  {src, std::size_t(sw) * sh * 2}});
    if (src) source.Unlock();
    out.Unlock();
    return ok;
}

} // namespace ra2::gpu::backdrop
