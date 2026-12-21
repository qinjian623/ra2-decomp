// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ra2_wide.h"

namespace ra2::map_text {
// The original INI path widened individual bytes. Accept UTF-8 in new maps
// and keep that original interpretation for legacy single-byte names.
template<std::size_t Capacity, class Ini>
inline void read(const Ini& ini, const char* section, const char* key,
                 const char* fallback, wchar_t* out)
{
    static_assert(Capacity > 1);
    char text[3 * Capacity + 1]{};
    ini.Get_String(section, key, fallback, text, sizeof(text));
    auto n = ra2_mbstowcs(out, text, Capacity - 1);
    if (n >= Capacity) {
        n = 0;
        while (n + 1 < Capacity && text[n]) {
            out[n] = static_cast<unsigned char>(text[n]);
            ++n;
        }
    }
    out[n] = 0;
}

// Fixed-size fields count UTF-16 units. An extension character needs two.
inline void finish(wchar_t* out, std::size_t limit)
{
    if (limit && (out[limit - 1] & 0xfc00) == 0xd800) --limit;
    out[limit] = 0;
}
} // namespace ra2::map_text
