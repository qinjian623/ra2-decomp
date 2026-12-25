# SPDX-License-Identifier: GPL-3.0-or-later
"""Describe original blitter specializations and submit each clipped rectangle once."""
from pathlib import Path
import re


def replace(text, key, value):
    if text.count(key) != 1:
        raise RuntimeError(f"Expected a single sprite staging match for {key!r}")
    return text.replace(key, value)


def style(match):
    """Read the actual tables owned by each concrete blitter, after Set_Remap."""
    signature, name, body = match.group(1, 2, 3)
    kind = name.removeprefix("RLE")
    flags = []
    palette, remap, light, levels, mask = "nullptr", "nullptr", "nullptr", "1", "0"
    if kind.startswith("BlitTrans"):
        flags.append("SkipZero")
    if kind in ("BlitPlain", "BlitTrans"):
        flags.append("RawPixels")
    if "Darken" in kind:
        flags.append("Darken")
    if "TranslateTable" in body:
        palette = "TranslateTable"
    if "RemapDest" in kind:
        palette, levels = "RemapTable", "sizeof(T) == 1 ? 1u : 256u"
        flags.append("MapTarget")
    elif "RemapTable" in body:
        remap = "*RemapTable" if "ZRemap" in kind else "RemapTable"
        flags.append("MapSource")
    if "T Mask;" in body:
        mask = "Mask"
    if "AlphaLightingRemap" in body:
        light = "AlphaLightingRemap->Get_Table(alpha_level)"
        levels = "unsigned(AlphaLightingRemap->Count)"
        flags.append("Lighting")
    if "ZRead" in kind:
        flags.append("DepthTest")
    if "ZReadWrite" in kind:
        flags.append("DepthWrite")
    if kind == "BlitPlainXlatZReadWrite":
        flags.append("ByteDepth")
    if name in ("RLEBlitTransZRemapXlatZReadWrite", "RLEBlitTransRemapDestZReadWrite"):
        # These legacy loops consume a separate signed value for the depth write.
        flags.append("DoubleShapeStep")
    if name == "BlitTransZRemapXlatAlphaZReadWrite":
        # This specialization keeps ap fixed until the next scanline.
        flags.append("RowLighting")
    if name in ("RLEBlitTransLucent25ZReadWrite", "RLEBlitTransLucent75ZReadWrite"):
        # Transparent runs advance the destination alone after Skip_Leading_Pixels.
        flags.append("CompactDepth")
    if "| tint;" in body:
        flags.append("Tinted")
    if "Warp" in kind:
        flags.append("Warp")
        if not name.startswith("RLE"):
            # Blit_Copy_Tinted invokes BlitForward with its default warp offset.
            flags.append("NoTintWarp")
    if "WriteAlpha" in kind:
        flags.append("BlendAlpha" if "lucent" in kind else "WriteAlpha")
    if "MultWriteAlpha" in kind:
        flags.append("MultiplyAlpha")
    if "NonzeroAlpha" in kind:
        flags.append("NonzeroAlpha")
    if "ZeroAlpha" in kind:
        flags.append("ZeroAlpha")
    for amount in ("25", "50", "75"):
        if "lucent" + amount in kind.lower():
            flags.append("Blend" + amount)
    bits = " | ".join(flags) or "0"
    if palette == "nullptr" and not set(flags).intersection(("RawPixels", "WriteAlpha", "Darken")):
        raise RuntimeError(f"Unknown sprite specialization {name}")
    return signature + f"""
        ra2::gpu::sprites::Style Sprite_Style(int alpha_level) const override {{
            using namespace ra2::gpu::sprites;
            return {{{bits}, sizeof(T), {palette}, {remap}, {light}, {levels}, {mask}}};
        }}
""" + body


def submit(compressed):
    gradient = "grad" if compressed else "gradient"
    extra = """
        sprite.rle = !ra2::gpu::voxel::cached(sbuffer);
        sprite.skip_left = leftmargin > 0 ? leftmargin : 0;
        sprite.skip_top = topmargin > 0 ? topmargin : 0;
        sprite.shape = zshape ? zshapelock : nullptr;
        sprite.shape_stride = zshapew;
        sprite.shape_width = zshapew - zpoint.X - leftmargin;
""" if compressed else """
        sprite.backwards = overlapped;
        if (packed) {
            // Full-width BlitForward uses one contiguous run and ignores tint.
            sprite.width = MIN(srect.Height * srect.Width, drect.Height * drect.Width);
            sprite.height = 1;
            sprite.dst_stride = sprite.width * dest.Bytes_Per_Pixel();
            sprite.src_stride = sprite.width * source.Bytes_Per_Pixel();
            sprite.tint = 0;
        }
"""
    release = "if (zshape && zshapelock) zshape->Unlock();" if compressed else ""
    return f"""
    ra2::gpu::Verify verify;
    if (ra2::gpu::active()) {{
        ra2::gpu::sprites::Draw sprite;
        sprite.style = blitter.Sprite_Style(alpha);
        sprite.dst = dbuffer;
        sprite.src = sbuffer;
        sprite.width = srect.Width;
        sprite.height = MIN(srect.Height, drect.Height);
        sprite.dst_stride = dest.Stride();
        sprite.src_stride = source.Stride();
        sprite.depth = ra2::gpu::sprites::ring(DepthBuffer, zbuffer_offset);
        sprite.light = ra2::gpu::sprites::ring(AlphaBuffer, abuffer_offset);
        sprite.z = current_z;
        sprite.fraction = z_fraction;
        sprite.numerator = z_step_numerator;
        sprite.denominator = z_step_denominator;
        sprite.increment = DepthBuffer ? {gradient}->WrapIncrement : 0;
        sprite.alpha = alpha;
        sprite.warp = warp_offset;
        sprite.tint = tint;
{extra}
        if (ra2::gpu::sprites::draw(sprite)) {{
            if (!ra2::gpu::verifying()) {{
                {release}
                dest.Unlock();
                source.Unlock();
                return true;
            }}
        }} else {{
            ra2::gpu::fallback(ra2::gpu::Family::sprites);
        }}
    }}
"""


def apply(tree: Path):
    header = tree / "include/blitter.h"
    text = replace(header.read_text(), '#include "win.h"', '#include "win.h"\n#include "sprites/sprites.h"')
    for name in ("Blitter", "RLEBlitter"):
        key = f"virtual ~{name}(void) {{}}"
        text = replace(text, key, key + "\n        virtual ra2::gpu::sprites::Style Sprite_Style(int) const { return {}; }")
    header.write_text(text)

    pattern = re.compile(r"(class (\w+) : public (?:RLE)?Blitter\s*\{\s*public:)(.*?\n};)", re.S)
    for filename, count in (("blitblit.h", 55), ("rlerle.h", 45)):
        header = tree / "include" / filename
        text, found = pattern.subn(style, header.read_text())
        if found != count:
            raise RuntimeError(f"{filename} contains {found} sprite classes, expected {count}")
        header.write_text(text)

    source = tree / "src/blit.cpp"
    text = replace(source.read_text(), '#include "rect.h"', '#include "rect.h"\n#include "sprites/legacy.h"\n#include <vector>')
    text = replace(text, "static char _temp_buf[256];", "")
    text = replace(text, "zshapelock = _temp_buf;", "zshapelock = nullptr;")
    # As in Bit_Blit, depth and lighting can be attached independently.
    step = "\n\t\t\tabuffer_offset += 2 * abuffer_pitch;\n\t\t\tabuffer_offset = AlphaBuffer->Wrap_Overflow(abuffer_offset);"
    text = replace(text, step, "\n\t\t}\n\t\tif (AlphaBuffer != NULL) {" + step)
    # Keep the shared surfaces asynchronous while obtaining their pixel addresses.
    # A failed submission synchronizes before the untouched legacy row loops.
    for key in ("Rect origdrect = ddrect;", "int leftmargin = srect.X - scliprect.X;"):
        text = replace(text, key, "ra2::gpu::DrawLock sprite_lock;\n\t" + key)
    packed = "drect.Width * dest.Bytes_Per_Pixel() == dest.Stride() && dest.Stride() == source.Stride()"
    text = replace(text, f"if ({packed}) {{", f"const bool packed = {packed};\n" + submit(False) + "\n\tif (packed) {")
    key = "// Compressed SHP rows are byte-packed."
    text = replace(text, key, submit(True) + """
    // The two ZReadWrite remappers advance the optional depth row twice
    // per opaque pixel. Only the CPU reference needs a materialized zero row.
    if (DepthBuffer && !zshape) {
        static thread_local std::vector<char> flat_depth;
        const auto bytes = size_t(srect.Width) * 2;
        if (flat_depth.size() < bytes) flat_depth.resize(bytes);
        zshapelock = flat_depth.data();
    }
    ra2::gpu::voxel::Rows voxel_rows(sbuffer, source.Get_Width(), source.Get_Height());
    """ + key)
    key = "if (sbuffer == NULL) {\n\t\tdest.Unlock();"
    text = replace(text, key, "if (sbuffer == NULL) {\n\t\tif (zshape && zshapelock) zshape->Unlock();\n\t\tdest.Unlock();")
    key = "dest.Unlock();\n\tsource.Unlock();\n\n\treturn(true);\n}\n\n// TEMPLATE:"
    text = replace(text, key, "if (zshape && zshapelock) zshape->Unlock();\n\t" + key)
    source.write_text(text)
