// SPDX-License-Identifier: GPL-3.0-or-later
#include "pcx_image.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>

namespace ra2::game {
namespace {
std::uint16_t rgb565(unsigned r, unsigned g, unsigned b)
{
    return std::uint16_t(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}
}

PcxImage decode_pcx(const Bytes& bytes)
{
    constexpr std::size_t header = 128, palette_size = 256 * 3;
    if (bytes.size() < header) throw std::runtime_error("truncated PCX header");
    const int planes = bytes[65];
    if (bytes[0] != 10 || bytes[1] > 5 || bytes[1] == 1 || bytes[2] > 1 ||
        bytes[3] != 8 || (planes != 1 && planes != 3))
        throw std::runtime_error("unsupported PCX format");

    const auto word = [&](int n) { return bytes[n] | (bytes[n+1] << 8); };
    const int width = word(8) - word(4) + 1, height = word(10) - word(6) + 1;
    const int stride = word(66);
    // F11 can write an odd stride. Padding belongs to each plane separately.
    if (width < 1 || height < 1 || width > 4096 || height > 4096 || stride < width)
        throw std::runtime_error("invalid PCX dimensions or stride");

    std::size_t end = bytes.size();
    const std::uint8_t* palette = nullptr;
    if (planes == 1) {
        if (end < header + 1 + palette_size || bytes[end - palette_size - 1] != 0x0c)
            throw std::runtime_error("missing PCX palette");
        end -= palette_size + 1;
        palette = bytes.data() + end + 1;
    }

    const bool rle = bytes[2] != 0;
    const std::size_t scan = stride * planes;
    // One packet can produce at most 63 bytes, never across scanlines.
    const auto minimum = rle ? (scan + 62) / 63 : scan;
    if ((end - header) / height < minimum) throw std::runtime_error("truncated PCX image");
    PcxImage image{width, height, {}};
    image.pixels.resize(std::size_t(width) * height);
    Bytes row(rle ? scan : 0);
    std::size_t pos = header;
    for (int y = 0; y < height; ++y) {
        const auto* line = bytes.data() + pos;
        if (!rle) {
            pos += scan;
        } else {
            for (std::size_t x = 0; x < scan;) {
                if (pos == end) throw std::runtime_error("truncated PCX scanline");
                auto value = bytes[pos++];
                std::size_t count = 1;
                if (value >= 0xc0) {
                    count = value & 0x3f;
                    if (!count || count > scan - x || pos == end)
                        throw std::runtime_error("invalid PCX run");
                    value = bytes[pos++];
                }
                std::fill_n(row.data() + x, count, value);
                x += count;
            }
            line = row.data();
        }
        auto* dest = image.pixels.data() + y * width;
        for (int x = 0; x < width; ++x) {
            if (palette) {
                const auto* color = palette + 3 * line[x];
                dest[x] = rgb565(color[0], color[1], color[2]);
            } else {
                dest[x] = rgb565(line[x], line[stride + x], line[2 * stride + x]);
            }
        }
    }
    // Write_PCX_File emits the palette marker even for RGB screenshots.
    if (pos != end && !(planes == 3 && end - pos == 1 && bytes[pos] == 0x0c))
        throw std::runtime_error("unexpected data after PCX scanlines");
    return image;
}
} // namespace ra2::game
