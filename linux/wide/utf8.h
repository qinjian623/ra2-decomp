// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace ra2::unicode {
// Decode one complete Unicode scalar. A zero result means malformed input.
inline unsigned decode(const char *text, std::size_t count, std::uint32_t &value)
{
    if (!count) return 0;
    const auto *bytes = reinterpret_cast<const unsigned char *>(text);
    if (*bytes < 0x80) {
        value = *bytes;
        return 1;
    }
    if (*bytes < 0xc2 || *bytes > 0xf4)
        return 0;
    unsigned length = *bytes < 0xe0 ? 2 : *bytes < 0xf0 ? 3 : 4;
    if (length > count)
        return 0;
    value = *bytes & (0x7f >> length);
    for (unsigned i = 1; i < length; ++i) {
        if ((bytes[i] & 0xc0) != 0x80)
            return 0;
        value = (value << 6) | (bytes[i] & 0x3f);
    }
    if ((length == 3 && value < 0x800) || (length == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff)
        return 0;
    return length;
}

} // namespace ra2::unicode
