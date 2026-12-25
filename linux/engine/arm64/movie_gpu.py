# SPDX-License-Identifier: GPL-3.0-or-later
"""Move only presentation of decoded VQA and Bink frames to Metal."""
from pathlib import Path


def replace(text: str, old: str, new: str, count: int = 1) -> str:
    if text.count(old) != count:
        raise ValueError(f"Expected {count} movie drawing sites for {old!r}")
    return text.replace(old, new)


def apply(tree: Path) -> None:
    for name in ("movies.cpp", "bfiofile2.cpp"):
        path = tree / "src" / name
        text = path.read_bytes().decode("latin1")
        text = replace(text, '#include "movie_fit.h"', '#include "movie_fit.h"\n#include "surface_ops.h"')
        if name == "bfiofile2.cpp":
            # BinkCopyToBuffer hands RGB565 samples to movie_fit.h. Preserve
            # normal decoder locks, only bypass the wait at a draw destination.
            text = replace(text, "surface->Lock(Point2D(0, 0))",
                           "ra2::gpu::lock_for_draw(*surface, Point2D(0, 0))", 3)
        else:
            text = buffered_frame(text)
        path.write_bytes(text.encode("latin1"))


def buffered_frame(text: str) -> str:
    start = text.index("\tunsigned short colors[256];", text.index("void VQHandle::Draw_Buffered_Frame("))
    end = text.index("\tconst void *src = BufferedFrame->Lock();", start)
    table = text[start:end].replace("\t\tif (!palette) return;\n", "")
    text = text[:start] + "\tif (indexed && !palette) return;\n" + text[end:]
    text = replace(text, "const void *src = BufferedFrame->Lock();",
                   "const void *src = ra2::gpu::lock_for_draw(*BufferedFrame);")
    text = replace(text, "DrawSurface->Lock(Point2D(target.X, target.Y))",
                   "ra2::gpu::lock_for_draw(*DrawSurface, Point2D(target.X, target.Y))")

    start = text.index("\t\tra2::movie::copy_frame(")
    end = text.index("\t\tDrawSurface->Unlock();", start)
    cpu = "".join("\t\t" + line for line in table.splitlines(True))
    cpu += "".join("\t" + line for line in text[start:end].splitlines(True))
    return text[:start] + """\t\tra2::gpu::Verify verify;
\t\tbool drawn = false;
\t\tif (indexed && ra2::gpu::active()) {
\t\t\tdrawn = ra2::gpu::cinematic::draw(dest, src,
\t\t\t\t{DrawSurface->Stride(), BufferedFrame->Stride(), InitialRect.Width, InitialRect.Height,
\t\t\t\t BufferedFrame->Get_Width(), BufferedFrame->Get_Height(),
\t\t\t\t target.X - InitialRect.X, target.Y - InitialRect.Y, target.Width, target.Height},
\t\t\t\t{palette, DSurface::RedLeft, DSurface::RedRight, DSurface::GreenLeft,
\t\t\t\t DSurface::GreenRight, DSurface::BlueLeft, DSurface::BlueRight});
\t\t\tif (!drawn) ra2::gpu::fallback(ra2::gpu::Family::cinematic);
\t\t}
\t\tif (!drawn || ra2::gpu::verifying()) {
""" + cpu + "\t\t}\n" + text[end:]
