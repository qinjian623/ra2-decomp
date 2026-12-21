// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace ra2::unicode {
inline bool high_surrogate(wchar_t unit) { return unit >= 0xd800 && unit < 0xdc00; }
inline bool low_surrogate(wchar_t unit) { return unit >= 0xdc00 && unit < 0xe000; }

// The input must be terminated or contain at least two units.
inline unsigned character_units(const wchar_t *text)
{
    return high_surrogate(text[0]) && low_surrogate(text[1]) ? 2u : 1u;
}

// Use a single fallback glyph for a character outside a BMP-only font.
inline wchar_t bmp_glyph(wchar_t unit)
{
    return high_surrogate(unit) || low_surrogate(unit) ? L'?' : unit;
}

inline std::size_t complete_prefix(const wchar_t *text, std::size_t count)
{
    return count && high_surrogate(text[count - 1]) ? count - 1 : count;
}

inline std::size_t prefix_length(const wchar_t *text, std::size_t limit)
{
    std::size_t len = 0;
    while (len < limit && text[len]) ++len;
    return complete_prefix(text, len);
}

// Decode one complete UTF-16 scalar. Zero means missing or malformed input.
inline unsigned decode(const wchar_t *text, std::size_t count, std::uint32_t &value)
{
    if (!count) return 0;
    value = text[0];
    if (low_surrogate(text[0])) return 0;
    if (!high_surrogate(text[0])) return 1;
    if (count < 2 || !low_surrogate(text[1])) return 0;
    value = 0x10000 + ((value - 0xd800) << 10) + text[1] - 0xdc00;
    return 2;
}

// The caller supplies space for two units.
inline unsigned encode(std::uint32_t value, wchar_t *out)
{
    if (value > 0x10ffff || (value >= 0xd800 && value < 0xe000)) return 0;
    if (value < 0x10000) {
        out[0] = static_cast<wchar_t>(value);
        return 1;
    }
    value -= 0x10000;
    out[0] = static_cast<wchar_t>(0xd800 + (value >> 10));
    out[1] = static_cast<wchar_t>(0xdc00 + (value & 0x3ff));
    return 2;
}
} // namespace ra2::unicode
