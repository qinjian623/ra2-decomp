// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_pack.h"
#include <climits>
#include "always.h"
#include "lcwstraw.h"
#include "sun.h"
#include "xstraw.h"

namespace ra2 {
namespace {
constexpr int block_size = 8192;

// LCWStraw reads on demand. Check the entire series of length headers first
// so a surplus block or a partial header after the last row is not ignored.
bool complete_grid(const std::vector<std::uint8_t>& packed)
{
    if (packed.size() > INT_MAX) return false;
    unsigned remaining = MAP_CELL_TOTAL;
    for (std::size_t i = 0; i < packed.size();) {
        if (packed.size() - i < 4) return false;
        const unsigned size = packed[i] | (packed[i + 1] << 8);
        const unsigned plain = packed[i + 2] | (packed[i + 3] << 8);
        i += 4;
        if (!size || size > packed.size() - i || !plain || plain > block_size || plain > remaining)
            return false;
        remaining -= plain;
        i += size;
    }
    return remaining == 0;
}
} // namespace

bool decode_overlay_pack(const std::vector<std::uint8_t>& packed, std::vector<std::uint8_t>& cells)
{
    if (complete_grid(packed)) {
        BufferStraw source(packed.data(), static_cast<int>(packed.size()));
        LCWStraw decoder(LCWStraw::DECOMPRESS, block_size);
        decoder.Get_From(source);
        std::vector<std::uint8_t> output(MAP_CELL_TOTAL);
        if (decoder.Get(output.data(), MAP_CELL_TOTAL) == MAP_CELL_TOTAL) {
            cells.swap(output);
            return true;
        }
    }
    cells.clear();
    return false;
}
} // namespace ra2
