// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::movie {
// The standalone viewer can supply read-only aliases for subtitle files
// next to a chosen clip. Other players use the normal CCFileClass search.
struct CaptionFiles {
    const char* md = nullptr;
    const char* classic = nullptr;
};
inline thread_local CaptionFiles selected_captions;
} // namespace ra2::movie
