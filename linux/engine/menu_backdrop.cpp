// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <vector>

#include "always.h"
#include "bsurface.h"
#include "draw.h"
#include "msanim.h"
#include "menu_backdrop.h"
#ifdef __APPLE__
#include "backdrop/backdrop.h"
#endif

namespace ra2::game {
namespace {
// Keep the metal rim at its original thickness. The interior coordinates
// can extend beyond the source image on the longer axis of a wide screen.
constexpr int rim = 12;
int sample(int n, int target, int source, int fitted)
{
    if (n < rim) return n;
    if (n >= target - rim) return source - (target - n);
    return rim + (n - (target - fitted) / 2) * (source - 2 * rim) / fitted;
}
}

bool fit_menu_panel(Surface& out, ConvertClass& palette, const SHPStruct* art,
                    const Rect& area, const Rect& panel, bool strip)
{
    if (!art || out.Bytes_Per_Pixel() != 2 || area.X || area.Y) return false;
    const int sw = art->Width, sh = art->Height;
    const int w = panel.Width, h = panel.Height;
    if ((sw == w && sh == h) || (strip && sw >= w)) return false;
    if (sw <= 2 * rim || sh <= 2 * rim || sw > 4096 || sh > 4096 ||
        w <= 2 * rim || h <= 2 * rim || w > 8192 || h > 8192 ||
        panel.X < 0 || panel.Y < 0 ||
        panel.X > std::min(area.Width, out.Get_Width()) - w ||
        panel.Y > std::min(area.Height, out.Get_Height()) - h) return false;

    BSurface source(sw, sh, 2);
    source.Fill(0);
    Draw_Shape(source, palette, reinterpret_cast<const ShapeSet*>(art), 0,
               Point2D(0, 0), source.Get_Rect(), SHAPE_WIN_REL);

    int fw = w - 2 * rim, fh = h - 2 * rim;
    if (!strip) {
        // Fit the faction emblem without changing its aspect ratio.
        const int iw = sw - 2 * rim, ih = sh - 2 * rim;
        if (fw * ih > fh * iw) fw = fh * iw / ih;
        else fh = fw * ih / iw;
        if (!fw || !fh) return false;
    }
#ifdef __APPLE__
    ra2::gpu::Verify compare;
    if (ra2::gpu::active()) {
        if (ra2::gpu::backdrop::scale(out, source, panel, fw, fh, rim)) {
            if (!ra2::gpu::verifying()) return true;
        } else {
            ra2::gpu::fallback(ra2::gpu::Family::surface);
        }
    }
#endif
    std::vector<int> columns(w);
    for (int x = 0; x < w; ++x) columns[x] = sample(x, w, sw, fw);

    auto* dst = static_cast<unsigned short*>(out.Lock(Point2D(panel.X, panel.Y)));
    if (!dst) return false;
    auto* src = static_cast<const unsigned short*>(source.Lock());
    const int pitch = out.Stride() / 2;
    for (int y = 0; y < h; ++y) {
        const int sy = sample(y, h, sh, fh);
        for (int x = 0; x < w; ++x) {
            const int sx = columns[x];
            int u = sx, v = sy;
            // Continue the radial background from just inside the rim.
            if (x >= rim && x < w - rim && (sx < rim || sx >= sw - rim)) {
                u = sx < rim ? rim : sw - rim - 1;
                if (y >= rim && y < h - rim)
                    v = sh / 2 + (sy - sh / 2) * (u - sw / 2) / (sx - sw / 2);
            } else if (y >= rim && y < h - rim && (sy < rim || sy >= sh - rim)) {
                v = sy < rim ? rim : sh - rim - 1;
                if (x >= rim && x < w - rim)
                    u = sw / 2 + (sx - sw / 2) * (v - sh / 2) / (sy - sh / 2);
            }
            dst[x] = src[v * sw + u];
        }
        dst += pitch;
    }
    source.Unlock();
    out.Unlock();
    return true;
}
}
