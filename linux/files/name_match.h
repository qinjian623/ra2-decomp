// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../wide/upper.h"
#include "../wide/utf8.h"
#include <string_view>

namespace ra2::files {
// Read one filename character. Linux also accepts arbitrary non-UTF-8
// filenames. Keep bad bytes distinct from one another and from all scalars.
inline std::uint32_t next_name_char(std::string_view& text)
{
    const auto first = static_cast<unsigned char>(text.front());
    if (first < 128) {
        text.remove_prefix(1);
        return unicode::upper(first);
    }
    std::uint32_t ch{};
    const auto count = unicode::decode(text.data(), text.size(), ch);
    text.remove_prefix(count ? count : 1);
    if (!count) return 0x110000u + first;
    return unicode::upper(ch);
}

inline bool equal_name(std::string_view a, std::string_view b)
{
    while (!a.empty() && !b.empty())
        if (next_name_char(a) != next_name_char(b)) return false;
    return a.empty() && b.empty();
}
} // namespace ra2::files
