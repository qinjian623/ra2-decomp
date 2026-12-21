// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::audio {
// Each package contains a matching AUDIO.IDX and AUDIO.BAG. Use one
// edition for sound effects, even when both music albums are available.
inline constexpr const char* sound_archives[] = {
    "AUDIOMD.MIX", "MIXFILES/AUDIOMD.MIX", "AUDIO.MIX", "MIXFILES/AUDIO.MIX"
};
} // namespace ra2::audio
