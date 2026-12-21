// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

struct IStream;

namespace ra2::storage
{
struct SaveContents {
    unsigned blocks = 0;
    std::uint64_t bytes = 0;
};

// Check the compressed stream without constructing any saved objects.
// A minimum size also requests the current engine's end marker check.
// On success the stream is rewound for loading.
bool inspect_contents(IStream* content, SaveContents& result, unsigned minimum_game_bytes = 0);
}
