// SPDX-License-Identifier: GPL-3.0-or-later
#include "sprite_rle.h"
#include "rle.h"

#include <stdexcept>

namespace ra2 {
using Bytes = std::vector<std::uint8_t>;

Bytes encode_sprite_line(const Bytes& pixels)
{
    if (pixels.size() > UINT16_MAX)
        throw std::length_error("Sprite width exceeds 16 bits");

    // The VC6 compressor checks the next byte before checking the length.
    // A nonzero sentinel also prevents a final zero run growing by one.
    Bytes source = pixels;
    source.push_back(1);
    Bytes line(2 + pixels.size() * 2);
    int count = RLEEngine{}.Compress(source.data(), line.data() + 2, static_cast<int>(pixels.size()));
    if (count > UINT16_MAX - 2)
        throw std::length_error("Compressed sprite line exceeds 16 bits");
    line.resize(count + 2);
    line[0] = static_cast<std::uint8_t>(line.size());
    line[1] = static_cast<std::uint8_t>(line.size() >> 8);
    return line;
}

Bytes decode_sprite_line(const Bytes& line, std::size_t width)
{
    if (width > UINT16_MAX)
        throw std::length_error("Sprite width exceeds 16 bits");
    if (line.size() < 2 || line.size() != (std::size_t(line[1]) << 8) + line[0])
        throw std::invalid_argument("Invalid sprite line length");

    // The original decompressor has no output bound. Check the complete
    // stream before passing it to the engine.
    std::size_t decoded = 0;
    for (std::size_t i = 2; i < line.size(); ++i) {
        if (line[i] == 0) {
            if (++i == line.size() || line[i] == 0)
                throw std::invalid_argument("Invalid sprite zero run");
            decoded += line[i];
        } else {
            ++decoded;
        }
    }
    if (decoded != width)
        throw std::invalid_argument("Incorrect sprite width");
    Bytes pixels(width);
    if (width)
        RLEEngine{}.Decompress(line.data() + 2, pixels.data(), static_cast<int>(line.size() - 2));
    return pixels;
}
}
