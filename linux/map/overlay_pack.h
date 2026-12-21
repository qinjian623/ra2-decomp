// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace ra2 {
// Decode the binary bytes after Base64. Both OverlayPack and OverlayDataPack
// cover the entire 512 x 512 grid, in row-major order. Failure clears cells.
bool decode_overlay_pack(const std::vector<std::uint8_t>& packed, std::vector<std::uint8_t>& cells);
} // namespace ra2
