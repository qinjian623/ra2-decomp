# SPDX-License-Identifier: GPL-3.0-or-later
"""Use the font's own bitmap, spacing, clipping and animated colors."""
from pathlib import Path


def apply(tree: Path):
    path = tree / "src/bitfont.cpp"
    text = path.read_bytes().decode("latin1")
    for before, after in [
        ('#include "bitfont.h"', '#include "bitfont.h"\n#include "surface_ops.h"'),
        ('pGraphBuffer = (short *)surface->Lock(Point2D(0, 0));',
         'pGraphBuffer = (short *)ra2::gpu::lock_for_draw(*surface, Point2D(0, 0));'),
        ('int height = InternalPTR->FontHeight;\n\tif (IsClipped) {',
         '''int height = InternalPTR->FontHeight;
    ra2::gpu::Verify compare;
    auto paint = [&](int left, int top, int w, int h) {
        if (!ra2::gpu::active()) return false;
        if (ra2::gpu::glyph(pGraphBuffer + (top * PitchDiv2 + left), PitchDiv2 * 2, w, h,
                            color, data + (top - y) * Stride, Stride, left - x))
            return !ra2::gpu::verifying();
        ra2::gpu::fallback(ra2::gpu::Family::text);
        return false;
    };
    if (IsClipped) {'''),
        ('for (int row = clipped.Top; row <= clipped.Bottom; ++row) {',
         '''if (paint(clipped.Left, clipped.Top, clipped.Right - clipped.Left + 1, clipped.Bottom - clipped.Top + 1))
                return next;
            for (int row = clipped.Top; row <= clipped.Bottom; ++row) {'''),
        ('short * line = pGraphBuffer + (PitchDiv2 * y + x);',
         '''if (paint(x, y, width, height)) return next;
    short * line = pGraphBuffer + (PitchDiv2 * y + x);'''),
    ]:
        if text.count(before) != 1:
            raise RuntimeError(f"bitfont.cpp: expected one occurrence of {before!r}")
        text = text.replace(before, after)
    path.write_bytes(text.encode("latin1"))

    path = tree / "src/wwmous.cpp"
    text = path.read_bytes().decode("latin1").replace('#include "ra2_ddraw.h"',
                                                     '#include "ra2_ddraw.h"\n#include "metal_batch.h"')
    for name in ("Save_Background", "Restore_Background", "Draw_Mouse", "Erase_Mouse", "Raw_Draw_Mouse"):
        start = text.index("{", text.index("void WWMouseClass::" + name + "("))
        text = text[:start+1] + "\n    ra2::gpu::CursorDraw cursor_draw;" + text[start+1:]
    assert '#include "metal_batch.h"' in text
    path.write_bytes(text.encode("latin1"))
    owner_draw(tree / "src/ownrdraw.cpp")
    image_cache(tree / "src/srfcache.cpp")


def section(text, begin, end, expression, condition=""):
    """Replace only the pixel loop. Unlock, clipping and layout stay in the game."""
    from textwrap import indent, dedent
    start = text.index(begin)
    stop = text.index(end, start)
    start = text.rfind("\n", 0, start) + 1
    stop = text.rfind("\n", 0, stop) + 1
    loop = text[start:stop]
    padding = loop[:len(loop) - len(loop.lstrip())]
    compare = f'''{{
    ra2::gpu::Verify compare;
    bool reference = true;
    if (ra2::gpu::active(){condition}) {{
        if (ra2::gpu::{expression}) reference = ra2::gpu::verifying();
        else ra2::gpu::fallback(ra2::gpu::Family::surface);
    }}
    if (reference) {{
{indent(dedent(loop).rstrip(), "        ")}
    }}
}}
'''
    return text[:start] + indent(compare, padding) + text[stop:]


MASKS = "{ODRComponentMask, ODGComponentMask, ODBComponentMask}"


def owner_draw(path):
    text = path.read_bytes().decode("latin1").replace('#include "ownrdraw.h"',
                                                     '#include "ownrdraw.h"\n#include "surface_ops.h"')
    for surface in ("VisibleSurface", "AlternateSurface", "surface", "background"):
        text = text.replace(f'{surface}->Lock();', f'ra2::gpu::lock_for_draw(*{surface});')
    text = text.replace('surface.Lock();', 'ra2::gpu::lock_for_draw(surface);')
    text = text.replace('surf.Lock(startpoint);', 'ra2::gpu::lock_for_draw(surf, startpoint);')

    # Several controls cache a private darkened copy of their parent.
    for anchor, begin, end, expr in (
        ("int total = client.right * client.bottom;", "for (int i = 0; i < total;", "surface->Unlock();",
         "fill(pixels, surface->Stride(), 2, client.right, client.bottom, 0, (unsigned char)data->alpha)"),
        ("int total = width * height;", "if (total > 0) {", "if (surfptr != NULL) {",
         "fill(surfptr, surface->Stride(), 2, width, height, 0, (unsigned char)data->alpha)"),
        ("int pixel_count = client_rect.right * client_rect.bottom;", "for (int i = 0; i < pixel_count;",
         "if (pixels != NULL) {", "fill(pixels, background->Stride(), 2, client_rect.right, client_rect.bottom, 65535, (unsigned char)data->alpha)"),
        ("void __fastcall OwnerDraw::ODDrawDimmedBackground(", "for (int i = 0; i < surface->Get_Width() * surface->Get_Height();",
         "surface->Unlock();", "fill(surfptr, surface->Get_Width() * 2, 2, surface->Get_Width(), surface->Get_Height(), 0, (unsigned char)alpha)"),
        ("void __fastcall OwnerDraw::ODDrawGradientRect(", "for (int row = 0; row < rect.Height;", "surface.Unlock();",
         "gradient(surfptr + rect.Y * (surface.Stride()/2) + rect.X, surface.Stride(), run, rect.Height, color, rect.Width)"),
        ("void __fastcall ODDrawBevelDarken(Rect const &rect, Surface &surface, int xpos, int ypos)\n{",
         "for (y = rect.Y;", "surface.Unlock();",
         "bevel(surfptr + rect.Y * stride + rect.X, surface.Stride(), rect.Width, rect.Height, xpos, ypos)"),
        ("void __fastcall ODFillRectTrans(Rect * rect, Surface * surface, unsigned short color, int alpha)\n{",
         "for (int y = rect->Y;", "surface->Unlock();",
         "fill(pixels + rect->Y * stride + rect->X, surface->Stride(), 2, rect->Width, rect->Height, color, (unsigned char)alpha)"),
        ("bool ODDrawEdgeGlow(Surface & surf,", "if (startpoint.Y == endpoint.Y) {", "surf.Unlock();",
         """line((char*)buffer + (endpoint.Y < startpoint.Y ? (endpoint.Y - startpoint.Y) * surf.Stride() : 0),
             surf.Stride(), bpp, endpoint.X - startpoint.X, endpoint.Y - startpoint.Y,
             color, nullptr, 0, 1, (unsigned char)steps)"""),
    ):
        if expr.startswith(("fill(", "line(", "gradient(", "bevel(")):
            expr = expr[:-1] + ", " + MASKS + ")"
        head = text.index(anchor)
        text = text[:head] + section(text[head:], begin, end, expr)
    path.write_bytes(text.encode("latin1"))


def bitmap_cache(text):
    """Cache paletted icons. BMP rows include alignment padding, BSurface rows do not."""
    begin = text.index("unsigned char *bitmap_palette_data;", text.index("bool SurfaceCacheClass::CacheBMP("))
    end = text.index("Wstring key(name);", begin)
    return text[:begin] + """BITMAPFILEHEADER filehead{};
    BITMAPINFOHEADER header{};
    const size_t prefix = sizeof(filehead) + sizeof(header);
    if (!bitmap || bytes <= 0 || size_t(bytes) < prefix || (bpp != 1 && bpp != 2)) return false;
    const auto *data = static_cast<const unsigned char *>(bitmap);
    memcpy(&filehead, data, sizeof(filehead));
    memcpy(&header, data + sizeof(filehead), sizeof(header));
    const int width = header.biWidth, height = header.biHeight;
    const unsigned entries = header.biClrUsed ? header.biClrUsed : 256;
    if (header.biSize != sizeof(header) || header.biBitCount != 8 || header.biCompression ||
        width < 1 || height < 1 || entries > 256 || prefix + entries * sizeof(RGBQUAD) > filehead.bfOffBits ||
        filehead.bfOffBits > unsigned(bytes) || size_t(width) * height * bpp > INT_MAX) return false;
    const size_t stride = (size_t(width) + 3) & ~size_t(3);
    if (stride * height > size_t(bytes) - filehead.bfOffBits) return false;
    SurfaceCacheEntry new_entry;
    memset(new_entry.palette, 0, sizeof(new_entry.palette));
    const unsigned char *palette = data + prefix;
    if (bpp == 1) memcpy(new_entry.palette, palette, MIN(sizeof(new_entry.palette), entries * sizeof(RGBQUAD)));
    unsigned short pal16[256]{};
    for (unsigned i = 0; i < entries; ++i) {
        const auto *rgb = palette + 4 * i;
        pal16[i] = bpp == 1 ? i : DSurface::Build_Hicolor_Pixel(rgb[2], rgb[1], rgb[0]);
    }
    const auto *pixels = data + filehead.bfOffBits;
    auto *surface = new BSurface(width, height, bpp);
    auto *out = static_cast<unsigned char *>(ra2::gpu::lock_for_draw(*surface));
    if (!out) { delete surface; return false; }
    {
        ra2::gpu::Verify compare;
        bool drawn = ra2::gpu::active() && ra2::gpu::indexed(out, surface->Stride(), bpp, width, height,
                                                             pixels, int(stride), pal16, true);
        if (!drawn) ra2::gpu::fallback(ra2::gpu::Family::surface);
        if (!drawn || ra2::gpu::verifying()) {
            for (int y = 0; y < height; ++y) {
                const auto *src = pixels + (height - 1 - y) * stride;
                auto *dst = out + y * surface->Stride();
                for (int x = 0; x < width; ++x) {
                    if (bpp == 2) reinterpret_cast<unsigned short *>(dst)[x] = pal16[src[x]];
                    else dst[x] = pal16[src[x]];
                }
            }
        }
    }
    surface->Unlock();
    new_entry.surf = surface;
    """ + text[end:]


def image_cache(path):
    text = path.read_bytes().decode("latin1").replace('#include "srfcache.h"',
                                                     '#include "srfcache.h"\n#include "particles.h"\n#include <climits>')
    text = bitmap_cache(text)
    # RLE decoding stays in the image reader. Expand its palette in one
    # dispatch, including the in-place 8-bit red mask used by menu controls.
    start = text.index("bool SurfaceCacheClass::CachePCX(")
    end = text.index("new_entry.surf = surf;", start)
    pcx = text[start:end]
    pcx = pcx.replace("surf->Lock();", "ra2::gpu::lock_for_draw(*surf);")
    pcx = pcx.replace("pcx->Lock();", "ra2::gpu::lock_for_draw(*pcx);")
    pcx = section(pcx, "for (i = 0; i < rect.Width * rect.Height; i++)",
                  "pcx->Unlock();", """indexed(s, surf->Stride(), 2, rect.Width, rect.Height, p,
                    pcx->Stride(), pal16, false)""")
    red = pcx.index("if (red_channel && bpp == 1)")
    mask = pcx[red:].replace("Rect rect = surf->Get_Rect();", """Rect rect = surf->Get_Rect();
        unsigned short red[256];
        for (int j = 0; j < 256; ++j) red[j] = pal[j].Get_Red();""")
    mask = section(mask, "for (i = 0; i < rect.Width * rect.Height; i++)", "surf->Unlock();",
                   "indexed(s, surf->Stride(), 1, rect.Width, rect.Height, s, surf->Stride(), red, false)")
    text = text[:start] + pcx[:red] + mask + text[end:]
    for surface in ("tosurface", "fromsurface", "masksurface"):
        text = text.replace(f'{surface}.Lock();', f'ra2::gpu::lock_for_draw({surface});')
    text = section(text, "for (row = 0; row < rect.Height;", "fromsurface.Unlock();",
                   """tiled(dest + rect.Y * dest_pitch + rect.X, dest_pitch * 2, rect.Width, rect.Height,
                       src, src_pitch * 2, image.Width, image.Height, x_margin+x, y_margin+y)""")
    text = section(text, "for (int y = 0; y < area.Height;", "tosurface.Unlock();",
                   """copy565(dest + area.Y * pitch + area.X, pitch * 2, area.Width, area.Height,
                    src, area.Width * 2, area.Width, area.Height, 0, 0, area.Width, area.Height,
                    dest == src, {(unsigned short)trans, (unsigned short)trans})""")
    text = section(text, "for (int y = top_clip; y < image_rect.Height - src_y;", "tosurface.Unlock();",
                   """masked(dest + dst_stride * (rect.Y + dst_y_center) + rect.X + dst_x_center, dst_stride * 2,
                    image_rect.Width - right_clip - src_x, image_rect.Height - src_y - top_clip,
                    palette ? (const void*)(palsource + top_clip * src_stride + src_x)
                            : (const void*)(source + top_clip * src_stride + src_x), src_stride,
                    mask + top_clip * src_stride + src_x, palette ? pal16 : nullptr, """ + MASKS + ")")
    path.write_bytes(text.encode("latin1"))
