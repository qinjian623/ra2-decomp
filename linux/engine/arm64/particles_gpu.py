# SPDX-License-Identifier: GPL-3.0-or-later
"""Batch water/resource glints without replaying the game's random state."""
from pathlib import Path


def edit(path, edits):
    text = path.read_bytes().decode("latin1")
    text = text.replace('#include "always.h"', '#include "always.h"\n#include "particles.h"')
    for before, after in edits:
        if text.count(before) != 1:
            raise ValueError(f"{path.name} expected one match for {before!r}")
        text = text.replace(before, after)
    path.write_bytes(text.encode("latin1"))


def apply(tree: Path):
    src = tree / "src"
    edit(src / "tactical.cpp", [
        ("TileSurface->Lock();", "ra2::gpu::lock_for_draw(*TileSurface);"),
        ("surface->Lock();\n\t\tSurface * savedlogical", "ra2::gpu::lock_for_draw(*surface);\n\t\tSurface * savedlogical"),
        ("unsigned short * buffer = (unsigned short *)LogicalSurface->Lock();", """
        std::vector<ra2::gpu::PointColor> glints;
        unsigned short * buffer = (unsigned short *)ra2::gpu::lock_for_draw(*LogicalSurface);"""),
        ("((unsigned short *)((char *)buffer + pixel.Y * pitch))[pixel.X] = DSurface::Build_Hicolor_Pixel(fx->Current[0], fx->Current[1], fx->Current[2]);",
         """glints.push_back({unsigned(pixel.X), unsigned(pixel.Y),
                                        unsigned(DSurface::Build_Hicolor_Pixel(fx->Current[0], fx->Current[1], fx->Current[2]))});"""),
        ("LogicalSurface->Unlock();\n\t\t}\n\t}\n}\n\nstatic inline Coord Tile_Center", """
            if (!glints.empty()) {
                ra2::gpu::Verify compare;
                // The GPU path compacts pixels with overlapping coordinates.
                // Keep the original order for the independent reference draw.
                auto original = ra2::gpu::verifying() ? glints : std::vector<ra2::gpu::PointColor>{};
                bool drawn = ra2::gpu::active() &&
                    ra2::gpu::sparks(buffer, pitch, LogicalSurface->Get_Height(), glints);
                if (!drawn) ra2::gpu::fallback(ra2::gpu::Family::effects);
                if (!drawn || ra2::gpu::verifying()) {
                    for (const auto& v : (original.empty() ? glints : original))
                        ((unsigned short *)((char *)buffer + v.y * pitch))[v.x] = v.color;
                }
            }
            LogicalSurface->Unlock();
        }
    }
}

static inline Coord Tile_Center"""),
    ])
    # The visibility test must read the GPU's current A/Z buffers. Compute
    # interpolation once on the host using the game's original double values.
    edit(src / "particle.cpp", [
        ("unsigned short * aptr = (unsigned short*)AlphaBuffer->Get_Buffer_Offset(alpha_point);",
         """ra2::gpu::Verify compare;
                    if (ra2::gpu::active()) {
                        ra2::gpu::DrawLock guard;
                        Point2D depth_point = pixel - Point2D(0, DepthBuffer->Get_Bounds().Y);
                        int z = (unsigned short)(DepthBuffer->Get_Bounds().Y + DepthBuffer->Get_Scroll_Delta(pixel.Y))
                                - TacticalMap->Z_Lepton_To_Pixel(PositionCoord.Z) - 50;
                        if (ColorIndex >= 0 && ColorIndex + 1 < Class->ColorList.Count()) {
                            RGBClass a = ColorIndex == 0 ? Color : Class->ColorList[ColorIndex];
                            RGBClass b = Class->ColorList[ColorIndex+1];
                            auto mix = [&](int first, int second) { return int(first * (1.0 - ColorAccum) + second * ColorAccum); };
                            void* target = LogicalSurface->Lock(pixel);
                            bool ok = target && ra2::gpu::particle(target,
                                (void*)AlphaBuffer->Get_Buffer_Offset(alpha_point),
                                (void*)DepthBuffer->Get_Buffer_Offset(depth_point), z,
                                mix(a.Get_Red(),b.Get_Red()), mix(a.Get_Green(),b.Get_Green()), mix(a.Get_Blue(),b.Get_Blue()));
                            if (target) LogicalSurface->Unlock();
                            if (ok && !ra2::gpu::verifying()) return;
                            if (!ok) ra2::gpu::fallback(ra2::gpu::Family::effects);
                        } else ra2::gpu::fallback(ra2::gpu::Family::effects);
                    }
                    ra2::gpu::Reference reference;
                    unsigned short * aptr = (unsigned short*)AlphaBuffer->Get_Buffer_Offset(alpha_point);"""),
    ])
    edit(src / "xsurface.cpp", [
        ("int pitch = Stride() >> 1;\n\n\tint bottom = point.Y + rady;", """ra2::gpu::Verify compare;
    if (ra2::gpu::active()) {
        void* dst = ra2::gpu::lock_for_draw(*this);
        bool ok = dst && Bytes_Per_Pixel() == 2 && ra2::gpu::ellipse(dst, Stride(), Get_Width(), Get_Height(),
                      point.X, point.Y, radx, rady, cliprect.X, cliprect.Y, cliprect.Width, cliprect.Height, color);
        if (dst) Unlock();
        if (ok && !ra2::gpu::verifying()) return true;
        if (!ok) ra2::gpu::fallback(ra2::gpu::Family::effects);
    }
    ra2::gpu::Reference reference;
    int pitch = Stride() >> 1;

    int bottom = point.Y + rady;"""),
    ])
    edit(src / "egos.cpp", [
        ("unsigned short *bsurf = (unsigned short *)CreditsBackgroundSurface->Lock();", """
        unsigned short *bsurf = (unsigned short *)ra2::gpu::lock_for_draw(*CreditsBackgroundSurface);"""),
        ("if (bsurf) {\n\t\t\tint step", """if (bsurf) {
            ra2::gpu::Verify compare;
            bool rendered = ra2::gpu::active() && ra2::gpu::fade_credits(bsurf, CreditsBackgroundSurface->Stride(),
                                                                       VideoModeWidth, VideoModeHeight);
            if (!rendered) ra2::gpu::fallback(ra2::gpu::Family::effects);
            if (!rendered || ra2::gpu::verifying()) {
            int step"""),
        ("CreditsBackgroundSurface->Unlock();", "}\n            CreditsBackgroundSurface->Unlock();"),
    ])
