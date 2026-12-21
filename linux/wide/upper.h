// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace ra2::unicode {
// The bundled 32-bit libc may have no C.UTF-8 data on the host. Use the
// same one-scalar mapping for UTF-8 paths and in-place UTF-16 conversion.
inline std::uint32_t upper(std::uint32_t ch)
{
    if (ch < 128) return ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
    struct Range {
        std::uint32_t first, last, step;
        int delta;
    };
    static constexpr Range ranges[] = {
#include "upper.inc"
    };
    const auto r = std::lower_bound(std::begin(ranges), std::end(ranges), ch,
        [](const Range& row, std::uint32_t value) { return row.last < value; });
    if (r == std::end(ranges) || ch < r->first || (ch - r->first) % r->step) return ch;
    return static_cast<std::uint32_t>(static_cast<int>(ch) + r->delta);
}
} // namespace ra2::unicode
