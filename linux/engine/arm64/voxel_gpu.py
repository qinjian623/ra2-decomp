# SPDX-License-Identifier: GPL-3.0-or-later
"""Connect the ARM64 VXL projection and pose cache to the Metal command batch."""
from pathlib import Path


def replace(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError(f"Expected one VXL insertion point for {old!r}")
    return text.replace(old, new)


def engine(text: str) -> str:
    return replace(text, '#include "always.h"', '#include "always.h"\n#include "voxel/engine.h"')


def targets(text: str) -> str:
    return text.replace("VoxelDrawBuffer", "VoxelColorTarget").replace("VoxelDrawZBuffer", "VoxelDepthTarget")


def library(text: str) -> str:
    text = engine(targets(text))
    text = replace(text, "Data = new unsigned char[DataSize];", """Data = static_cast<unsigned char *>(ra2::gpu::allocate(DataSize));
\tif (!Data) Data = new unsigned char[DataSize];""")
    text = replace(text, "delete [] Data;", """if (ra2::gpu::managed(Data)) ra2::gpu::release(Data);
\t\telse delete [] Data;""")
    calls = (
        ("VoxelDrawFunctions[funcnum](&arg);", "funcnum, Data, DataSize"),
        ("Draw_Shadow(&arg, voxel.ShadowSurface, voxel.ShadowX, voxel.ShadowY);",
         "ra2::gpu::voxel::shadow, Data, DataSize, voxel.ShadowSurface, voxel.ShadowX, voxel.ShadowY"),
    )
    for cpu, args in calls:
        text = replace(text, cpu, f"""ra2::gpu::Verify verify;
\tif (ra2::gpu::voxel::draw(arg, {args})) {{
\t\tif (!ra2::gpu::verifying()) return;
\t}} else {{
\t\tra2::gpu::fallback(ra2::gpu::Family::voxel);
\t}}
\t{cpu}""")
    return text


def system(text: str) -> str:
    text = engine(text)
    # Leave the original arrays and their global BSurface views in place.
    begin = text.index("unsigned char * VoxelDrawSystem::Get_Surface_Buffer")
    tail = targets(text[begin:])
    tail = tail.replace("sizeof(VoxelColorTarget)", "sizeof(VoxelDrawBuffer)")
    tail = tail.replace("sizeof(VoxelDepthTarget)", "sizeof(VoxelDrawZBuffer)")
    text = text[:begin] + tail
    text = replace(text, "return(VoxelColorTarget);", """ra2::gpu::touch(VoxelColorTarget);
\treturn(VoxelColorTarget);""")
    text = replace(text, "return(&VoxelSurface);", """if (VoxelColorTarget != VoxelDrawBuffer) {
\t\tstatic BSurface shared(VOXEL_BITMAP_WIDTH, VOXEL_BITMAP_HEIGHT, VOXEL_BITMAP_BPP, VoxelColorTarget);
\t\treturn &shared;
\t}
\treturn(&VoxelSurface);""")

    first = text.index("\tif (_need_buffer_init) {")
    last = text.index("\n\tMinVoxelBounds =", first)
    cpu = "".join("\t" + line if line.strip() else line for line in text[first:last].splitlines(True))
    text = text[:first] + """\tra2::gpu::voxel::prepare();
\tra2::gpu::Verify verify;
\tconst Rect & r = LastRenderRect;
\tconst bool full = _need_buffer_init || r.X < 0 || r.Y < 0 ||
\t\tr.X + r.Width >= VOXEL_BITMAP_WIDTH || r.Y + r.Height >= VOXEL_BITMAP_HEIGHT;
\tbool drawn = ra2::gpu::voxel::clear({VoxelColorTarget, VoxelDepthTarget},
\t\tfull ? 0 : r.X, full ? 0 : r.Y,
\t\tfull ? VOXEL_BITMAP_WIDTH : r.Width + 1,
\t\tfull ? VOXEL_BITMAP_HEIGHT : r.Height + 1, _need_buffer_init || EnableZBuffer);
\tif (!drawn) ra2::gpu::fallback(ra2::gpu::Family::voxel);
\tif (!drawn || ra2::gpu::verifying()) {
""" + cpu + """\t}
\t_need_buffer_init = false;
""" + text[last:]
    for name, buffer in (("Clear_Buffer", "VoxelColorTarget"), ("Clear_Z_Buffer", "VoxelDepthTarget")):
        for args in ("void", "int x, int y, int width, int height", "SurfaceRegion & region"):
            signature = f"void VoxelDrawSystem::{name}({args})\n{{"
            text = replace(text, signature, signature + f"\n\tra2::gpu::touch({buffer});")
    return text


def cache(text: str) -> str:
    text = engine(text)
    text = replace(text, '#include "surface.h"', '#include "surface.h"\n#include "voxdrsys.h"')
    lock = "unsigned char * data = (unsigned char *)surface.Lock(region.Bounds.TopLeft);"
    return replace(text, lock, """if (ra2::gpu::active() && &surface == VoxelDrawSystem::Get_Surface() &&
\t\tregion.Bounds.Width > 0 && region.Bounds.Width <= VOXEL_BITMAP_WIDTH &&
\t\tregion.Bounds.Height > 0 && region.Bounds.Height <= VOXEL_BITMAP_HEIGHT) {
\t\tunsigned bytes = unsigned(header->Width) * header->Height;
\t\tif (VoxelBytes > ra2::gpu::voxel::cache_size - bytes) return NULL;
\t\tif (auto * pixels = ra2::gpu::voxel::save(VoxelColorTarget,
\t\t\t\tregion.Bounds.X, region.Bounds.Y, header->Width, header->Height, VoxelBytes)) {
\t\t\theader->Data = pixels;
\t\t\tVoxelBytes += bytes;
\t\t\treturn header;
\t\t}
\t\tra2::gpu::fallback(ra2::gpu::Family::voxel);
\t}

\t""" + lock)


def cache_header(text: str) -> str:
    text = replace(text, "void Reset(void) { Cursor = Buffer; }",
                   "void Reset(void) { Cursor = Buffer; VoxelBytes = 0; }")
    return replace(text, "unsigned int Size;", "unsigned int VoxelBytes = 0;\n\t\tunsigned int Size;")


def apply(tree: Path) -> None:
    for filename, convert in (("src/voxlib.cpp", library), ("src/voxdrsys.cpp", system),
                              ("src/stbuffer.cpp", cache), ("include/stbuffer.h", cache_header)):
        path = tree / filename
        # The matching tree can contain non-UTF-8 strings. Preserve all bytes.
        path.write_bytes(convert(path.read_bytes().decode("latin1")).encode("latin1"))
