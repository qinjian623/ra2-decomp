// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace ra2
{
struct MapPreview {
    int width, height;
    std::vector<std::uint8_t> rgb; // top to bottom, three bytes per pixel
};

// Read the preview embedded in a text map, without loading terrain or rules.
// Throws std::invalid_argument if the map has no preview or contains invalid data.
MapPreview read_map_preview(const std::vector<std::uint8_t> &bytes);
} // namespace ra2
