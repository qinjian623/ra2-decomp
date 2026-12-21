// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ra2 {
// PreviewPack and IsoMapPack5 have the same Base64 + chunked LZO encoding.
// The engine's LZOStraw also needs the original (validated) compressed bytes.
struct MapPack {
    std::vector<std::uint8_t> packed, plain;
};

std::vector<std::uint8_t> decode_map_section(std::string_view encoded, const std::string& section);
MapPack read_map_pack(std::string_view encoded, std::size_t limit, const char* section);
} // namespace ra2
