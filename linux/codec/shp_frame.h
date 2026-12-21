// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

namespace ra2 {
struct IndexedFrame {
    int width, height;
    unsigned count;
    std::vector<std::uint8_t> pixels;
};

// Returns a full SHP canvas. Index zero also covers pixels outside the crop.
IndexedFrame read_shp_frame(const std::vector<std::uint8_t>& bytes, unsigned index);
} // namespace ra2
