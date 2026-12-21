// SPDX-License-Identifier: GPL-3.0-or-later
#include "shp_frame.h"
#include "sprite_rle.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace ra2 {
using Bytes = std::vector<std::uint8_t>;

IndexedFrame read_shp_frame(const Bytes& shp, unsigned index)
{
    auto word = [&](std::size_t p) { return shp.at(p) + (shp.at(p + 1) << 8); };
    int w = word(2), h = word(4);
    unsigned count = word(6);
    if (word(0) != 0 || !w || !h || w > 4096 || h > 4096 || index >= count ||
        8 + 24 * count > shp.size())
        throw std::invalid_argument("Invalid SHP header or frame index");
    auto p = 8 + 24 * index;
    int x = word(p), y = word(p + 2), width = word(p + 4), height = word(p + 6);
    std::size_t pos = word(p + 20) | (unsigned(word(p + 22)) << 16);
    if (x + width > w || y + height > h ||
        (width && height && (pos < 8 + 24 * count || pos >= shp.size())))
        throw std::invalid_argument("Invalid SHP frame bounds");
    Bytes pixels(w * h);
    for (int j = 0; width && j < height; ++j) {
        bool compressed = shp[p + 8] & 2;
        std::size_t n = compressed ? word(pos) : width;
        if (n > shp.size() - pos)
            throw std::invalid_argument("Truncated SHP row");
        auto out = pixels.begin() + (y + j) * w + x;
        if (compressed) {
            Bytes encoded(shp.begin() + pos, shp.begin() + pos + n);
            if (n < 2 || !normalize_shp_row(encoded.data() + 2, n - 2, width))
                throw std::invalid_argument("Incorrect SHP row width or transparent run");
            auto row = decode_sprite_line(encoded, width);
            std::copy(row.begin(), row.end(), out);
        } else {
            std::copy_n(shp.begin() + pos, width, out);
        }
        pos += n;
    }
    return {w, h, count, std::move(pixels)};
}
} // namespace ra2
