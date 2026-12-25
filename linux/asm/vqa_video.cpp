// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

// Game entry points from src/unvq_asm.asm and src/vqa_uncomp.asm.
#include "vqalib/unvq.h"
#include "vqalib/cmp.h"

extern "C" unsigned short *HicolorTable;
namespace {
using Byte = unsigned char;
using Size = decltype(VQA_LCW_Uncompress(nullptr, nullptr, 0));

enum class Color { Indexed, Direct, Table };

// VQA1 stores the low bytes of all block indices before the high bytes.
// Indexed solid blocks use 0xffxx. For 16-bit blocks the top bit is the
// marker, and the remaining 15 bits are a color or a color table index.
template<unsigned Height, Color Mode, bool Half = false, bool Alternate = false>
void draw(const Byte *book, const Byte *indices, Byte *dest, Size columns, Size rows, Size pitch)
{
    constexpr unsigned bytes = Mode == Color::Indexed ? 1 : 2;
    constexpr unsigned scale = Half ? 2 : 1;
    constexpr unsigned block_bytes = 4 * Height * bytes;
    const Size count = rows * columns;
    pitch *= bytes;
    for (Size y = 0; y < rows; ++y) {
        for (Size x = 0; x < columns; ++x) {
            const Size i = y * columns + x;
            const unsigned id = indices[i] | (indices[count + i] << 8);
            const bool solid = id >= (bytes == 1 ? 0xff00u : 0x8000u);
            unsigned color = bytes == 1 ? id & 255u : id & 0x7fffu;
            if (Mode == Color::Table && solid)
                color = HicolorTable[color];
            for (unsigned j = 0; j < Height; j += Alternate ? 2 : scale) {
                // TABLE_ALT paints rows 0 and 2, leaving the field between
                // them untouched. HALF instead decimates both dimensions.
                Byte *row = dest + ((y * Height + j) / scale) * pitch + x * 4 / scale * bytes;
                for (unsigned k = 0; k < 4; k += scale) {
                    const unsigned offset = id * block_bytes + (4 * j + k) * bytes;
                    *row++ = solid ? static_cast<Byte>(color) : book[offset];
                    if constexpr (bytes == 2)
                        *row++ = solid ? static_cast<Byte>(color >> 8) : book[offset + 1];
                }
            }
        }
    }
}

unsigned read16(const Byte *&src)
{
    const unsigned value = src[0] | (src[1] << 8);
    src += 2;
    return value;
}
} // namespace

extern "C" {
#define RA2_UNVQ(name, ...) \
    void name(Byte *book, Byte *indices, Byte *dest, Size columns, Size rows, Size pitch) \
    { draw<__VA_ARGS__>(book, indices, dest, columns, rows, pitch); }
RA2_UNVQ(ASM_UnVQ_4x2,             2, Color::Indexed)
RA2_UNVQ(ASM_UnVQ_4x4,             4, Color::Indexed)
RA2_UNVQ(ASM_UnVQ_4x4_HALF,        4, Color::Indexed, true)
RA2_UNVQ(ASM_UnVQ1_C1_4x4,         4, Color::Direct)
RA2_UNVQ(ASM_UnVQ1_C1_TABLE,       4, Color::Table)
RA2_UNVQ(ASM_UnVQ1_C1_TABLE_ALT,   4, Color::Table, false, true)
#undef RA2_UNVQ

Size VQA_LCW_Uncompress(const char *source, char *dest, Size limit)
{
    if (!source || !dest || !limit)
        return 0;
    auto *src = reinterpret_cast<const Byte *>(source);
    auto *out = reinterpret_cast<Byte *>(dest);
    const bool relative = *src == 0;
    if (relative)
        ++src;

    Size written = 0;
    while (written < limit) {
        const unsigned command = *src++;
        if (command == 0x80)
            break;
        const Size left = limit - written;
        if (command >= 0x80 && command < 0xc0) {
            const unsigned length = command & 63;
            for (unsigned i = 0; i < length && i < left; ++i)
                out[written++] = *src++;
        } else if (command == 0xfe) {
            const unsigned length = read16(src);
            const Byte color = *src++;
            for (unsigned i = 0; i < length && i < left; ++i)
                out[written++] = color;
        } else {
            const bool small = command < 0x80;
            const unsigned length = small ? (command >> 4) + 3 :
                                    command == 0xff ? read16(src) : (command & 63) + 3;
            const unsigned offset = small ? ((command & 15) << 8) | *src++ : read16(src);
            const Size start = small || relative ? written - offset : offset;
            if (start >= written && length)
                break;
            // A run can read pixels just written by the same run.
            for (unsigned i = 0; i < length && i < left; ++i)
                out[written++] = out[start + i];
        }
    }
    return written;
}
} // extern "C"
