# SPDX-License-Identifier: GPL-3.0-or-later
"""Batch repeated high-level effects while retaining the exact CPU reference."""
from pathlib import Path


def apply(tree: Path):
    path = tree / "src/ovrlight.cpp"
    text = path.read_bytes().decode("latin1")
    text = text.replace('#include "ovrlight.h"', '#include "ovrlight.h"\n#include "surface_ops.h"')
    for index, args in (("i", "i * 2 + 1, 12, true"),
                        ("i+SPOTLIGHT_SURFACE_COUNT", "i - int(int(ISO_TILE_PIXEL_W * Rule->SpotlightRadius) / -358.4), 128 - i * 6, false")):
        start = f"SpotLightSurfaces[{index}]->Fill(0);"
        assert text.count(start) == 1
        text = text.replace(start, f'''ra2::gpu::Verify compare;
            if (ra2::gpu::active()) {{
                auto& dst = *SpotLightSurfaces[{index}];
                auto* bytes = ra2::gpu::lock_for_draw(dst);
                bool queued = bytes && ra2::gpu::spotlight(bytes, {args});
                if (bytes) dst.Unlock();
                if (queued) {{
                    if (!ra2::gpu::verifying()) continue;
                }} else ra2::gpu::fallback(ra2::gpu::Family::effects);
            }}
            ra2::gpu::Reference reference;
            {start}''')
    text = text.replace("if (XSurface::Prep_For_Blit(*dsurf,", "ra2::gpu::DrawLock mask_lock;\n            if (XSurface::Prep_For_Blit(*dsurf,")
    start = text.index("if (flags == 0 && (unsigned)colormode")
    end = text.index("dsurf->Unlock();", start)
    text = text[:start] + """ra2::gpu::Verify compare;
                bool reference = true;
                if (ra2::gpu::active()) {
                    if (colormode == COLORMODE_565 && !SpotLightMMXBuffer &&
                        ra2::gpu::light_mask(dbuffer, stride, srect.Width, srect.Height, sbuffer, flags)) {
                        reference = ra2::gpu::verifying();
                    } else ra2::gpu::fallback(ra2::gpu::Family::effects);
                }
                if (reference) {
                """ + text[start:end] + "}\n                " + text[end:]
    path.write_bytes(text.encode("latin1"))

    path = tree / "src/ion.cpp"
    text = path.read_bytes().decode("latin1")
    text = text.replace('#include "warp.h"', '#include "warp.h"\n#include "surface_ops.h"')
    for old, new in [
        ('void * buffer = surface->Lock(Point2D(0, 0));',
         '''ra2::gpu::Verify compare;
    void * buffer = ra2::gpu::lock_for_draw(*surface, Point2D(0, 0));'''),
        ('unsigned short alpha = TimeWarpTicksLeft * 255 / TimeWarpDuration;',
         '''unsigned short alpha = TimeWarpTicksLeft * 255 / TimeWarpDuration;
    if (ra2::gpu::active()) {
        if (DSurface::Get_Primary_Color_Mode() == COLORMODE_565 &&
            ra2::gpu::whiteout(buffer, surface->Stride(), width, height, alpha)) {
            if (!ra2::gpu::verifying()) { surface->Unlock(); return; }
        } else ra2::gpu::fallback(ra2::gpu::Family::effects);
    }'''),
        ('unsigned short * dest = (unsigned short *)CompositeSurface->Lock(Point2D(0, 0));',
         '''ra2::gpu::Verify compare;
    unsigned short * dest = (unsigned short *)ra2::gpu::lock_for_draw(*CompositeSurface, Point2D(0, 0));'''),
        ('unsigned short const * source = (unsigned short const *)TimeWarpSnapshot->Lock(Point2D(0, 0));',
         'unsigned short const * source = (unsigned short const *)ra2::gpu::lock_for_draw(*TimeWarpSnapshot, Point2D(0, 0));'),
        ('TimeWarpTwist, sin_tab)) {', '''TimeWarpTwist, sin_tab) || ra2::gpu::verifying()) {
                ra2::gpu::sync();'''),
    ]:
        if text.count(old) != 1:
            raise ValueError(f"ion.cpp: expected one occurrence of {old!r}")
        text = text.replace(old, new)
    assert 'surface_ops.h' in text
    path.write_bytes(text.encode("latin1"))
