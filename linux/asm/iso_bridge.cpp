// SPDX-License-Identifier: GPL-3.0-or-later
// Convert the current game's IsoBlitState to the old ASM rectangle format.
// iso_state.h is extracted from src/isotype.cpp by build_i386.py.
#include "iso_state.h"

namespace {
struct IsoRectangle {
    int width, height;
    unsigned unused8[2];
    unsigned base_depth, depth_skip, alpha_skip, surface_skip, image_skip;
    unsigned unused24[7];
    unsigned short *depth, *alpha, *dest;
    const unsigned char *pixels, *pixel_depth;
    unsigned unused54;
    unsigned short *palette;
    unsigned unused5c[13];
    unsigned short *light;
};
static_assert(sizeof(void *) == 4 && sizeof(IsoRectangle) == 0x94);
static_assert(__builtin_offsetof(IsoRectangle, depth) == 0x40);
static_assert(__builtin_offsetof(IsoRectangle, pixels) == 0x4c);
static_assert(__builtin_offsetof(IsoRectangle, palette) == 0x58);
static_assert(__builtin_offsetof(IsoRectangle, light) == 0x90);

void draw(IsoRectangle *rect)
{
    // Iso_Blit_Asm2 only saves EBP. The compiler must preserve EBX/ESI/EDI
    // for its SysV caller, in addition to handling the usual caller saves.
    asm volatile("pushl %0\n\t"
                 "call ra2_legacy_iso2\n\t"
                 "addl $4, %%esp"
                 : "+a"(rect)
                 :
                 : "ebx", "ecx", "edx", "esi", "edi", "cc", "memory");
}
} // namespace

extern "C" void Iso_Blit_Asm2(IsoBlitState *s)
{
    if (s->SpanWidth <= 0 || s->SpanHeight <= 0)
        return;

    // The original loops compare signed bytes. Tile larger rectangles so no
    // call crosses 127, keeping the original depth test and lookup tables.
    for (int left = s->SpanHeight; left > 0;) {
        int rows = left < 127 ? left : 127;
        for (int x = 0; x < s->SpanWidth;) {
            IsoRectangle r;
            r.height = rows;
            r.width = s->SpanWidth - x < 127 ? s->SpanWidth - x : 127;
            unsigned skip = s->SpanWidth - r.width;
            r.base_depth = s->BaseDepth;
            r.depth_skip = s->DepthWidth + skip;
            r.alpha_skip = s->AlphaWidth + skip;
            r.surface_skip = s->SurfacePitch + 2 * skip;
            r.image_skip = s->ImageRowStep + skip;
            r.depth = s->DepthPtr + x;
            r.alpha = s->AlphaPtr + x;
            r.dest = s->DestPtr + x;
            r.pixels = s->SrcPixel + x;
            r.pixel_depth = s->SrcDepth + x;
            r.palette = s->PixelTranslate;
            r.light = s->LightRemap;
            draw(&r);
            x += r.width;
        }
        s->SrcPixel += rows * (s->SpanWidth + s->ImageRowStep);
        s->SrcDepth += rows * (s->SpanWidth + s->ImageRowStep);
        s->DepthPtr += rows * (s->SpanWidth + s->DepthWidth);
        s->AlphaPtr += rows * (s->SpanWidth + s->AlphaWidth);
        auto dest = reinterpret_cast<unsigned char *>(s->DestPtr);
        dest += rows * (2 * s->SpanWidth + s->SurfacePitch);
        s->DestPtr = reinterpret_cast<unsigned short *>(dest);
        left -= rows;
    }
}
