// SPDX-License-Identifier: GPL-3.0-or-later
#include "sprite_rle.h"
#include <stdexcept>

using Bytes = std::vector<std::uint8_t>;

static bool invalid(const Bytes& line, std::size_t width)
{
    try {
        ra2::decode_sprite_line(line, width);
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}

int main()
{
    const Bytes pixels{1, 0, 0, 0, 3, 0};
    const Bytes line{8, 0, 1, 0, 3, 3, 0, 1};
    if (ra2::encode_sprite_line(pixels) != line || ra2::decode_sprite_line(line, 6) != pixels)
        return 1;
    if (ra2::encode_sprite_line(Bytes(256)) != Bytes{6, 0, 0, 255, 0, 1})
        return 2;
    for (const auto& data : {Bytes{}, Bytes(1), Bytes(256, 1), Bytes(65535)}) {
        if (ra2::decode_sprite_line(ra2::encode_sprite_line(data), data.size()) != data)
            return 3;
    }
    if (!invalid({}, 0) || !invalid({2}, 0) || !invalid({4, 0, 1}, 1) ||
        !invalid({3, 0, 0}, 1) || !invalid({4, 0, 0, 0}, 0) ||
        !invalid(line, 5) || !invalid(line, 7))
        return 4;
    try {
        ra2::encode_sprite_line(Bytes(65534, 1));
        return 5;
    } catch (const std::length_error&) {
        return 0;
    }
}
