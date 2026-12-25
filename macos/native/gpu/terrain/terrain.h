// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"

namespace ra2::gpu::terrain {

// The game scrolls A and Z by adding a flat offset to the pixel address.
// A single row can straddle the end of the allocation.
struct Ring {
    unsigned short* base;
    unsigned size, pitch, offset; // units of 16-bit pixels
};

template<class Buffer>
Ring ring(const Buffer* buffer, const unsigned short* first)
{
    if (!buffer) return {};
    const auto begin = buffer->Get_Buffer_Start();
    const auto end = buffer->Get_Buffer_End();
    const auto pos = reinterpret_cast<std::uintptr_t>(first);
    if (pos < begin || pos >= end || ((pos | begin | end) & 1)) return {};
    return {reinterpret_cast<unsigned short*>(begin), unsigned((end - begin) / 2),
            buffer->Get_Buffer_Width(), unsigned((pos - begin) / 2)};
}

// Each caller keeps a Verify alive until the original code has run. On
// ordinary frames a successful dispatch skips the entire software loop.
inline bool submitted(bool encoded)
{
    if (!encoded) fallback(Family::terrain);
    return encoded && !verifying();
}

enum class Shade : unsigned { palette, solid, erase_depth, stipple, blend };
struct Tile {
    unsigned short* destination;
    unsigned pitch;
    Ring alpha, depth;
    bool use_depth;
    const unsigned char *pixels, *heights;
    const unsigned short *palette, *light;
    int levels;
    int width, height, source_pitch; // zero pitch means a packed TMP diamond
    const unsigned char *starts, *lengths;
    const unsigned short* offsets;
    unsigned clip_top, base_depth, fill_depth, fog_color, half_mask;
    Shade shade;
};
bool draw(const Tile& tile);

// Work from the game's clipped spans. Keep the source format and the
// precomputed palette and lighting tables intact all the way to the GPU.
template<class State, class Alpha, class Depth>
bool blit(const State& s, Alpha* a, Depth* z, int levels, int pitch, bool use_depth,
          int extra_pitch, bool fill = false, bool wipe = false, bool fog = false, bool blend = false)
{
    Shade mode = Shade::palette;
    if (use_depth) {
        if (fill) mode = Shade::solid;
        else if (wipe) mode = Shade::erase_depth;
        else if (fog) mode = blend ? Shade::blend : Shade::stipple;
    }
    if (pitch <= 0 || (pitch & 1)) return false;
    return draw({s.DestPtr, unsigned(pitch / 2), ring(a, s.AlphaPtr),
                 use_depth ? ring(z, s.DepthPtr) : Ring{}, use_depth,
                 s.SrcPixel, use_depth ? s.SrcDepth : nullptr, s.PixelTranslate, s.LightRemap, levels,
                 s.SpanWidth, s.SpanHeight, extra_pitch, s.RowStartCol, s.RowRunLength, s.RowSrcOffset,
                 unsigned(s.ClipTop), s.BaseDepth, s.FillDepth, s.FogColor, s.HalfbrightMask, mode});
}

enum class Mask : unsigned { shroud, fog, brightness };
bool apply_mask(Mask mode, Ring alpha, int width, int height, const unsigned char* pixels, int pitch,
                const unsigned char* brightness = nullptr, const unsigned char* mask = nullptr,
                int mask_pitch = 0);

bool clear(Ring plane, int width, int height, unsigned short value, bool split_rows);
bool clear_run(Ring plane, int size, unsigned short value);
bool copy(Ring plane, int width, int height, unsigned short* dest, int byte_pitch);

} // namespace ra2::gpu::terrain
