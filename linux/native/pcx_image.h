// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "game_archive.h"

namespace ra2::game {
struct PcxImage {
    int width = 0, height = 0;
    std::vector<std::uint16_t> pixels; // Top left first, RGB565.
};

PcxImage decode_pcx(const Bytes& bytes);
} // namespace ra2::game
