// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

namespace ra2
{
using Bytes = std::vector<std::uint8_t>;
struct Frame {
    int width, height;
    std::vector<std::uint16_t> pixels;
};
Frame pattern(unsigned seed);
Frame read_frame(const Bytes &shp, const Bytes &pal, unsigned index);
} // namespace ra2
