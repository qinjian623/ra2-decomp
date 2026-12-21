// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include <string_view>

namespace ra2::net {
// Room codes and optional player labels use the same visible UTF-8 text.
inline bool visible_lan_text(std::string_view name)
{
    auto p = name.data();
    auto bytes = name.size();
    while (bytes) {
        const auto ch = SDL_StepUTF8(&p, &bytes);
        if (ch >= 32 && ch <= 126) continue; // Keep ASCII spaces and punctuation verbatim.
        // Reject malformed UTF-8 and hidden separators, direction controls,
        // zero-width characters and variation selectors in the wire name.
        // Both peers must agree even if the 32-bit C.UTF-8 locale is unavailable.
        if (ch < 0xa1 || ch == 0xfffd || (ch & 0xffff) >= 0xfffe ||
            (ch >= 0xfdd0 && ch <= 0xfdef) || ch == 0x1680 ||
            ch == 0xad || ch == 0x34f || ch == 0x61c || ch == 0x115f || ch == 0x1160 ||
            (ch >= 0x180b && ch <= 0x180f) || (ch >= 0x2000 && ch <= 0x200f) ||
            (ch >= 0x2028 && ch <= 0x202f) || (ch >= 0x205f && ch <= 0x206f) ||
            ch == 0x2800 || ch == 0x3000 || ch == 0x3164 || (ch >= 0xfe00 && ch <= 0xfe0f) ||
            ch == 0xfeff || ch == 0xffa0 || (ch >= 0xfff9 && ch <= 0xfffb) ||
            (ch >= 0xe0000 && ch <= 0xe01ef)) return false;
    }
    return true;
}
} // namespace ra2::net
