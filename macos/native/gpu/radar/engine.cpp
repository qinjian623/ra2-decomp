// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).
#include "always.h"
#include "radar/engine.h"
#include "rect.h"
#include "bsurface.h"
#include "dsurface.h"
#include "xsurface.h"
#include "surface_ops.h"

namespace ra2::gpu::radar {
namespace {
thread_local Updates* changes = nullptr;
thread_local Blips* blips = nullptr;

Format format()
{
    return {unsigned(DSurface::RedLeft), unsigned(DSurface::RedRight),
            unsigned(DSurface::GreenLeft), unsigned(DSurface::GreenRight),
            unsigned(DSurface::BlueLeft), unsigned(DSurface::BlueRight)};
}

bool submit(Surface& dst, const Background& queue, bool replay)
{
    auto* pixels = lock_for_draw(dst);
    if (!pixels) return false;
    const bool ok = queue.draw(pixels, dst.Stride());
    if (!ok && replay) {
        fallback(Family::radar);
        queue.replay(pixels, dst.Stride());
    }
    dst.Unlock();
    return ok;
}

bool compatible(const Surface& dest, const Surface& src)
{
    return dest.Bytes_Per_Pixel() == 2 && src.Bytes_Per_Pixel() == 2 &&
           dest.Get_Width() == src.Get_Width() && dest.Get_Height() == src.Get_Height();
}
}

Updates::Updates(bool collect)
{
    // Verification compares each update with the original CPU loop before
    // the next cell mutates BackgroundColors. Normal play batches them all.
    if (collect && !changes && active() && !verifying()) changes = this;
}

Updates::~Updates()
{
    if (changes == this) {
        changes = nullptr;
        flush();
    }
}

void Updates::flush()
{
    if (!queue_.empty()) {
        submit(*surface_, queue_, true);
        queue_ = Background{};
    }
}

bool Updates::append(Surface& surface, const RGBClass* rgb, Geometry g, Tile tile)
{
    if (surface_ != &surface) {
        flush();
        surface_ = &surface;
    }
    if (queue_.add(surface.Get_Width(), surface.Get_Height(), g, tile, rgb)) return true;
    // Preserve order before any direct CPU write or a changed geometry.
    flush();
    return false;
}

bool scale(Surface& dst, const RGBClass* rgb, int cells_w, int cells_h,
           float step_x, float step_y, float inv_area, Tile tile)
{
    static_assert(sizeof(RGBClass) == 3);
    if (!active() || dst.Bytes_Per_Pixel() != 2) return false;
    Geometry g{cells_w, cells_h, step_x, step_y, inv_area, format()};
    if (changes) return changes->append(dst, rgb, g, tile);
    Background queue;
    return queue.add(dst.Get_Width(), dst.Get_Height(), g, tile, rgb) && submit(dst, queue, false);
}

Blips::Blips(Surface* dest, Surface* src)
    : dest_(dest), background_(src), overlay_(dest ? dest->Get_Width() : 0, dest ? dest->Get_Height() : 0)
{
    if (!blips && active() && dest && src && compatible(*dest, *src)) blips = this;
}

Blips::~Blips() { flush(); }

bool plot(int x, int y, unsigned value)
{
    if (!blips) return false;
    blips->add(x, y, value);
    return true;
}

void Blips::flush()
{
    if (blips != this) return;
    blips = nullptr;
    if (overlay_.pixels().empty()) return;
    Verify check;
    auto* dst = lock_for_draw(*dest_);
    auto* src = lock_for_draw(*background_);
    bool ok = dst && src && overlay_.draw(dst, dest_->Stride(), src, background_->Stride(),
                                         DSurface::Build_Hicolor_Pixel(127, 127, 127));
    if (src) background_->Unlock();
    if (dst) dest_->Unlock();
    if (ok && !verifying()) return;
    if (!ok) fallback(Family::radar);
    // Use the original virtual calls for the reference, with nested
    // Put_Pixel acceleration suspended during this scope only.
    Reference cpu;
    const auto width = dest_->Get_Width();
    for (const auto& pixel : overlay_.pixels()) {
        Point2D at(pixel.index % width, pixel.index / width);
        int color = pixel.value;
        if (pixel.value == fog) {
            auto rgb = DSurface::Deconstruct_Hicolor_Pixel(background_->Get_Pixel(at));
            color = DSurface::Build_Hicolor_Pixel(rgb.Get_Red()/2, rgb.Get_Green()/2, rgb.Get_Blue()/2);
        } else if (pixel.value == terrain) {
            color = background_->Get_Pixel(at);
        }
        dest_->Put_Pixel(at, color);
    }
}

void restore(Surface& dest, Surface& src, int x, int y, int width, int height)
{
    const Rect rect(x, y, width, height);
    if (!rect.Is_Valid()) return;
    Verify check;
    bool ok = false;
    if (active() && compatible(dest, src)) {
        // The bounding box of dirty radar cells can extend past the last
        // column or row. Use the engine's clipping before locking either
        // surface and retain the original box for the CPU comparison.
        Rect to = rect, from = rect;
        if (!Blit_Clip(to, dest.Get_Rect(), from, src.Get_Rect())) return;
        auto* out = lock_for_draw(dest, to.Top_Left());
        auto* in = lock_for_draw(src, from.Top_Left());
        ok = out && in && copy565(out, dest.Stride(), to.Width, to.Height, in, src.Stride(),
                                  from.Width, from.Height, 0, 0, to.Width, to.Height, false);
        if (in) src.Unlock();
        if (out) dest.Unlock();
    }
    if (ok && !verifying()) return;
    if (!ok) fallback(Family::radar);
    Reference cpu;
    dest.Blit_From(rect, src, rect);
}
} // namespace ra2::gpu::radar
