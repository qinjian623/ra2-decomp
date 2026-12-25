// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

// Palette and spot-light operations from src/winasm.asm.
namespace {
using Byte = unsigned char;
using Word = unsigned short;

unsigned clamp8(unsigned component)
{
    return component > 255 ? 255 : component;
}

template<unsigned R, unsigned G, unsigned B>
struct Pixel {
    static Word combine(unsigned r, unsigned g, unsigned b)
    {
        return ((r >> (8 - R)) << (G + B)) | ((g >> (8 - G)) << B) | (b >> (8 - B));
    }

    static void adjust(const Byte *rgb, Word *dest, int r, int g, int b, int intensity,
                       const bool *mask)
    {
        // Palette index zero is transparent, even when its RGB is nonzero.
        dest[0] = 0;
        for (unsigned i = 1; i < 256; ++i) {
            const unsigned red = mask[i] ? r : intensity;
            const unsigned green = mask[i] ? g : intensity;
            const unsigned blue = mask[i] ? b : intensity;
            dest[i] = combine(clamp8((rgb[3 * i] * red) >> 16),
                              clamp8((rgb[3 * i + 1] * green) >> 16),
                              clamp8((rgb[3 * i + 2] * blue) >> 16));
        }
    }

    static Word brighten(Word pixel, unsigned amount)
    {
        const auto add = [amount](unsigned value) {
            return clamp8(value + ((value * amount) >> 8));
        };
        const unsigned r = (pixel >> (G + B)) & ((1u << R) - 1);
        const unsigned g = (pixel >> B) & ((1u << G) - 1);
        const unsigned b = pixel & ((1u << B) - 1);
        return combine(add(r << (8 - R)), add(g << (8 - G)), add(b << (8 - B)));
    }

    static Word brighten_lookup(unsigned rgb, unsigned amount)
    {
        // The MMX entry points receive SpotLightMMXBuffer, a table of
        // expanded 0xRRGGBB pixels. Retain the per-format MMX packing,
        // including its distinct 6:5:5 green mask.
        const auto lane = [amount](unsigned value) {
            value &= 255;
            return clamp8(value + ((value * amount) >> 8)) >> (R + G + B == 15 ? 3 : 2);
        };
        const unsigned r = lane(rgb >> 16), g = lane(rgb >> 8), b = lane(rgb);
        if constexpr (R == 6)
            return (r << 10) | ((g << 4) & 0x423a0a60u) | (b >> 1);
        if constexpr (B == 6)
            return ((r << 10) & 0xf800) | (g << 6) | b;
        if constexpr (G == 6)
            return ((r << 10) & 0xf800) | (g << 5) | (b >> 1);
        return (r << 10) | (g << 5) | b;
    }

    static void spot(const Byte *source, Word *dest, int mask_pitch, int row_pitch,
                     int width, int height, const int *table)
    {
        for (int y = 0; y < height; ++y) {
            const auto *mask = source + y * mask_pitch;
            auto *row = reinterpret_cast<Word *>(reinterpret_cast<Byte *>(dest) + y * row_pitch);
            for (int x = 0; x < width; ++x) {
                if (const unsigned amount = mask[x]) {
                    const Word c = row[x];
                    row[x] = table ? brighten_lookup(table[c], amount) : brighten(c, amount);
                }
            }
        }
    }
};
} // namespace

extern "C" {
#define RA2_PALETTE(R, G, B) \
    void Adjust_Color_##R##G##B(void *src, void *dst, int r, int g, int b, int i, bool *m) \
    { Pixel<R, G, B>::adjust(static_cast<Byte *>(src), static_cast<Word *>(dst), r, g, b, i, m); } \
    void Brighten_Color_##R##G##B(Byte *m, Word *dst, int mp, int dp, int w, int h) \
    { Pixel<R, G, B>::spot(m, dst, mp, dp, w, h, nullptr); } \
    void MMX_Brighten_Color_##R##G##B(Byte *m, Word *dst, int mp, int dp, int w, int h, int *t) \
    { Pixel<R, G, B>::spot(m, dst, mp, dp, w, h, t); }
RA2_PALETTE(5, 5, 5)
RA2_PALETTE(5, 5, 6)
RA2_PALETTE(5, 6, 5)
RA2_PALETTE(6, 5, 5)
#undef RA2_PALETTE
} // extern "C"
