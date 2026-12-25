# SPDX-License-Identifier: GPL-3.0-or-later
"""Keep tactical visibility decisions in RadarClass, batch the pixel writes."""
from pathlib import Path


def apply(tree: Path) -> None:
    path = tree / "src/radar.cpp"
    text = path.read_bytes().decode("latin1")

    def change(before: str, after: str) -> None:
        nonlocal text
        if text.count(before) != 1:
            raise ValueError(f"Missing or ambiguous radar insertion point: {before!r}")
        text = text.replace(before, after)

    change('#include "always.h"', '#include "always.h"\n#include "radar/engine.h"')
    # Let the GPU sample the same area with the exact starting coordinates.
    # Keep the engine loop intact for comparisons and unsupported surfaces.
    lock = "\tunsigned short *data = (unsigned short *)BackgroundSurface->Lock();\n"
    change(lock, "")
    first = text.index("\tif (surf_top < surf_bottom) {")
    last = text.index("\tBackgroundSurface->Unlock();\n", first) + len("\tBackgroundSurface->Unlock();\n")
    cpu = "".join("\t" + line if line.strip() else line for line in (lock+text[first:last]).splitlines(True))
    text = text[:first] + """\tra2::gpu::Verify verify;
\tbool scaled = cell_width == RadarCellWidth && ra2::gpu::radar::scale(*BackgroundSurface,
\t\tBackgroundColors, RadarCellWidth, RadarCellHeight, pixels_per_cell_x, pixels_per_cell_y,
\t\tinv_area, {surf_left, surf_top, surf_right, surf_bottom, src_x, src_y});
\tif (!scaled) ra2::gpu::fallback(ra2::gpu::Family::radar);
\tif (!scaled || ra2::gpu::verifying()) {
""" + cpu + "\t}\n" + text[last:]
    header = "void RadarClass::Plot_Radar_Background(void)\n{"
    change(header, header + "\n\tra2::gpu::radar::Updates updates(BackgroundStack.Count() > 0);")

    # A single frame can reach the same location via multiple redraw lists.
    # Finish before events/beacons so they still paint over the map markers.
    batch = "ra2::gpu::radar::Blips blips(RadarSurface, BackgroundSurface);"
    header = "void RadarClass::Render_Tracked_Objects(void)\n{"
    change(header, header + "\n\t" + batch)
    change("if (CellRedrawRect.Is_Valid()) {", batch + "\n\t\tif (CellRedrawRect.Is_Valid()) {")
    change("RadarEventClass::Draw_Events();", "blips.flush();\n\t\tRadarEventClass::Draw_Events();")
    change("Render_Tracked_Objects();\n\t} else {", "Render_Tracked_Objects();\n\t} else {\n\t\t" + batch)

    for point, color, value in (
        ("point", "~color", "static_cast<unsigned short>(~color)"),
        ("point", "color", "static_cast<unsigned short>(color)"),
        ("point", "BackgroundSurface->Get_Pixel(point)", "ra2::gpu::radar::terrain"),
        ("point", "0", "0"),
        ("track->Position", "color", "static_cast<unsigned short>(color)"),
    ):
        put = f"RadarSurface->Put_Pixel({point}, {color});"
        change(put, f"if (!ra2::gpu::radar::plot({point}.X, {point}.Y, {value})) {put}")
    change("} else if (fog) {\n\t\tRGBClass rgb = DSurface::Deconstruct_Hicolor_Pixel(BackgroundSurface->Get_Pixel(point));",
           """} else if (fog) {
\t\tif (!ra2::gpu::radar::plot(point.X, point.Y, ra2::gpu::radar::fog)) {
\t\tRGBClass rgb = DSurface::Deconstruct_Hicolor_Pixel(BackgroundSurface->Get_Pixel(point));""")
    change("rgb.Get_Blue() / 2));\n\t} else if (!shadow)", "rgb.Get_Blue() / 2));\n\t\t}\n\t} else if (!shadow)")
    change("RadarSurface->Blit_From(CellRedrawRect, *BackgroundSurface, CellRedrawRect);",
           """ra2::gpu::radar::restore(*RadarSurface, *BackgroundSurface, CellRedrawRect.X,
\t\t\t\tCellRedrawRect.Y, CellRedrawRect.Width, CellRedrawRect.Height);""")
    change("RadarSurface->Blit_From(RadarSurface->Get_Rect(), *BackgroundSurface, BackgroundSurface->Get_Rect());",
           """ra2::gpu::radar::restore(*RadarSurface, *BackgroundSurface, 0, 0,
\t\t\tRadarSurface->Get_Width(), RadarSurface->Get_Height());""")
    path.write_bytes(text.encode("latin1"))
