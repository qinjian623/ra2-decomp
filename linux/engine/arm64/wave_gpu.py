# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage Metal wave, laser and blast effects while retaining the software reference."""
from pathlib import Path


def replace(text, key, value, count=1):
    if text.count(key) != count:
        raise RuntimeError(f"Expected {count} wave staging match(es) for {key!r}")
    return text.replace(key, value)


def beam(text, function, mode, sine=None):
    start = text.index(f"void WaveClass::{function}(")
    end = text.index("\n// FUNCTION:", start)
    body = text[start:end]
    pixels = "surfptr" if sine else "buffer"
    guard = f"unsigned short * {pixels} = (unsigned short *)LogicalSurface->Lock();"
    body = replace(body, guard, "ra2::gpu::Verify wave_check;\n    ra2::gpu::DrawLock wave_lock;\n    " + guard)
    lookup = (f"WaveEC, {sine}, ARRAY_SIZE({sine}), WaveIntensityTable, IntensityTable"
              if sine else "LaserEC, nullptr, 0, nullptr, nullptr")
    key = "Rasterize_Polygon(WaveShape, DrawData);"
    setup = "Init_Offset_Tables();" if sine else ""
    prepare = "Prepare_Fallback_Radius();" if sine else ""
    body = replace(body, key, f"""if (ra2::gpu::active()) {{
            {setup}
            if (!DrawData.Points && ra2::gpu::wave::submit(*LogicalSurface, {pixels}, *DepthBuffer,
                    cliprect, point, WaveStartMiddle, WaveShape.Vertices, WaveShape.Count,
                    TacticalRect.Y, zpix, ra2::gpu::wave::Mode::{mode},
                    {lookup}, DrawData.Count, DrawData.BaseY)) {{
                if (!ra2::gpu::verifying()) {{
                    LogicalSurface->Unlock();
                    return;
                }}
            }} else {{
                ra2::gpu::fallback(ra2::gpu::Family::effects);
            }}
        }}
        {prepare}
        {key}""")
    return text[:start] + body + text[end:]


def stage_wave(text):
    key = "void WaveClass::Init_Statics(void)"
    begin = text.index("\tfor (int x = 0; x < _RADIUS_TABLE_SIZE; x++)")
    end = text.index("\n\tint i;", begin)
    # The shader uses fastmath's original sqrt table directly.
    initialization = text[begin:end]
    text = text[:begin] + text[end:]
    text = replace(text, key, """static void Prepare_Fallback_Radius()
{
    static bool ready = false;
    if (ready) return;
""" + initialization + """
    ready = true;
}

""" + key)
    text = beam(text, "Draw_Sonic", "sonic", "SineTable")
    text = beam(text, "Draw_Magnetic_Wave", "magnetic", "MagneticBeamSineTable")
    return beam(text, "Draw_Laser", "laser")


def stage_ionblast(text):
    # AI reads the same displacement bytes as the renderer. The BSurface
    # lock on that path waits for any outstanding Metal initialization.
    begin = text.index("\t\tBlastSurfaces[frame]->Fill(-1);")
    end = text.index("\n\t\tif (256.0 - WaveSpeed > max_dist)", begin)
    cpu = text[begin:end]
    cpu = replace(cpu, "BlastSurfaces[frame]->Fill(-1);", "memset(field_pixels, -1, 512 * 256);")
    cpu = replace(cpu, "(char *)BlastSurfaces[frame]->Lock()", "field_pixels")
    text = text[:begin] + """        ra2::gpu::Verify field_check;
        ra2::gpu::DrawLock field_lock;
        char* field_pixels = (char*)BlastSurfaces[frame]->Lock();
        bool generated = ra2::gpu::wave::displacement(field_pixels, frame, WavePhaseSpeed, min_dist, max_dist);
        if (!generated) ra2::gpu::fallback(ra2::gpu::Family::effects);
        if (!generated || ra2::gpu::verifying()) {
""" + cpu + """
        }
        BlastSurfaces[frame]->Unlock();
""" + text[end:]
    key = "if (XSurface::Prep_For_Blit(*dest_surface,"
    text = replace(text, key, "ra2::gpu::Verify blast_check;\n        ra2::gpu::DrawLock blast_lock;\n        " + key)
    key = "draw_z -= 3;"
    return replace(text, key, key + """
            if (ra2::gpu::active()) {
                int x = dcliprect.X + drect.X, y = dcliprect.Y + drect.Y;
                auto target = ra2::gpu::wave::target(*dest_surface, dbuffer - y * (stride / 2) - x, *DepthBuffer);
                if (ra2::gpu::wave::blast(target, {sbuffer, SpiralIndexToSurfaceLUT, srect.Width,
                        srect.Height, x, y, drect.X, drect.Y, draw_z})) {
                    if (!ra2::gpu::verifying()) {
                        dest_surface->Unlock();
                        source_surface->Unlock();
                        return;
                    }
                } else {
                    ra2::gpu::fallback(ra2::gpu::Family::effects);
                }
            }""")


def apply(tree: Path):
    for name, transform in (("wave.cpp", stage_wave), ("ionblast.cpp", stage_ionblast)):
        path = tree / "src" / name
        text = replace(path.read_text(), '#include "zbuffer.h"', '#include "zbuffer.h"\n#include "wave/legacy.h"')
        path.write_text(transform(text))
