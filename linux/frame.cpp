// SPDX-License-Identifier: GPL-3.0-or-later
#include "frame.h"
#include "canvas.h"
#include "random.h"
#include "shp_frame.h"
#include "sprite_rle.h"
#include <algorithm>
#include <stdexcept>

void rgb24_to_rgb555(unsigned char *, int, int, int);

namespace ra2
{
static Frame convert(int w, int h, const Bytes &indices, const Bytes &palette)
{
    // hicolor.cpp packs RGB triples in place. Start with aligned storage.
    Frame frame{w, h, std::vector<std::uint16_t>((indices.size() * 3 + 1) / 2)};
    auto *rgb = reinterpret_cast<unsigned char *>(frame.pixels.data());
    for (auto i : indices) {
        std::copy_n(palette.data() + 3 * i, 3, rgb);
        rgb += 3;
    }
    rgb24_to_rgb555(reinterpret_cast<unsigned char *>(frame.pixels.data()), h, w, 1);
    frame.pixels.resize(indices.size());
    return frame;
}

Frame pattern(unsigned seed)
{
    constexpr int w = 320, h = 200;
    Bytes palette(768), pixels;
    RandomClass random(seed);
    for (int i = 1; i < 256; ++i) {
        palette[3 * i] = i;
        palette[3 * i + 1] = 255 - i;
        palette[3 * i + 2] = random(64, 255);
    }
    for (int y = 0; y < h; ++y) {
        Bytes row(w);
        for (int x = 0; x < w; ++x)
            if (x % 20 && y % 20)
                row[x] = 1 + x / 20 + 16 * (y / 20);
        auto decoded = decode_sprite_line(encode_sprite_line(row), w);
        if (decoded != row)
            throw std::runtime_error("RLE round trip failed");
        pixels.insert(pixels.end(), decoded.begin(), decoded.end());
    }
    auto frame = convert(w, h, pixels, palette);
    Canvas16 canvas(frame.pixels, w, h);
    canvas.rect(0, 0, w, h, 0x7fff);
    return frame;
}

// SHPStruct and SHPFrame in include/msanim.h use little-endian fields.
// Read offsets explicitly so host pointer size and packing cannot affect them.
Frame read_frame(const Bytes &shp, const Bytes &pal, unsigned index)
{
    if (pal.size() != 768 || *std::max_element(pal.begin(), pal.end()) > 63)
        throw std::invalid_argument("Expected 256 six-bit RGB palette entries");
    auto image = read_shp_frame(shp,index);
    Bytes palette = pal;
    for (auto &c : palette)
        c <<= 2;
    return convert(image.width, image.height, image.pixels, palette);
}
} // namespace ra2
