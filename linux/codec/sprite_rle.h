// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ra2 {

// The original compressor may count one transparent byte beyond the
// right edge (runcount <= length in RLEEngine::Compress). Only shorten
// that final run, on the in-memory SHP copy, before the engine sees it.
// The general-purpose RLE decoder still requires an exact width.
inline bool normalize_shp_row(std::uint8_t* src, std::size_t bytes, std::size_t width)
{
    std::size_t remaining = width;
    for (std::size_t i = 0; i < bytes; ++i) {
        if (!remaining) return false;
        if (src[i]) {
            --remaining;
        } else {
            if (++i == bytes || !src[i]) return false;
            if (src[i] > remaining) {
                if (i + 1 != bytes || src[i] != remaining + 1) return false;
                --src[i];
            }
            remaining -= src[i];
        }
    }
    return remaining == 0;
}

// A line starts with its total byte length (little-endian uint16).
// Throws std::length_error for oversized input, std::invalid_argument for
// malformed data or a decoded width different from the expected width.
std::vector<std::uint8_t> encode_sprite_line(const std::vector<std::uint8_t>& pixels);
std::vector<std::uint8_t> decode_sprite_line(const std::vector<std::uint8_t>& line, std::size_t width);
}
