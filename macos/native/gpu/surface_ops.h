// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"

namespace ra2::gpu {
template<class S, class... Args> void* lock_for_draw(S& surface, Args... args)
{
    DrawLock guard;
    return surface.Lock(args...);
}
struct Key {
    unsigned low = 1, high = 0;
};
// Before OwnerDraw initializes the control palette (e.g. a direct
// campaign launch), its component masks are all zero.
struct Masks {
    int red = 0xf800, green = 0x07e0, blue = 0x001f;
};
bool fill(void* dst, int pitch, int bpp, int w, int h, unsigned color, unsigned alpha = 256, Masks masks = {});
bool copy565(void* dst, int pitch, int w, int h, const void* src, int source_pitch,
             int source_w, int source_h, unsigned left, unsigned top, unsigned dest_w,
             unsigned dest_h, bool self, Key source_key = {}, Key dest_key = {});
bool line(void* dst, int pitch, int bpp, int dx, int dy, unsigned color,
          const bool* pattern = nullptr, int phase = 0, int increment = 1, int blend = -1, Masks masks = {});
bool glyph(void* dst, int pitch, int w, int h, unsigned color,
           const unsigned char* bits, int bit_pitch, int skip);
}

namespace ra2::gpu {
// A composite verification pass runs the original nested helpers on the CPU.
class Reference {
public:
    Reference();
    ~Reference();
    Reference(const Reference&) = delete;
    Reference& operator=(const Reference&) = delete;
};
bool spotlight(void* dst, int radius, int color, bool gradient);
bool light_mask(void* dst, int pitch, int w, int h, const void* mask, unsigned flags);
bool gradient(void* dst, int pitch, int w, int h, unsigned color, int length, Masks masks = {});
bool bevel(void* dst, int pitch, int w, int h, int left, int top, Masks masks = {});
bool tiled(void* dst, int pitch, int w, int h, const void* src, int source_pitch, int sw, int sh, int x, int y);
bool masked(void* dst, int pitch, int w, int h, const void* src, int stride, const unsigned char* mask,
            const unsigned short* palette, Masks masks = {});
bool whiteout(void* dst, int pitch, int w, int h, unsigned alpha);
}
