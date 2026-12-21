// SPDX-License-Identifier: GPL-3.0-or-later
#include "frame.h"
#include <stdexcept>

int main()
{
    ra2::Bytes pal(768), shp(32);
    pal[3] = 63;
    pal[7] = 63;
    shp[2] = 4;
    shp[4] = 2;
    shp[6] = 1;
    shp[8] = 1;
    shp[10] = 1;
    shp[12] = 3;
    shp[14] = 1;
    shp[16] = 3;
    shp[28] = 32;
    shp.insert(shp.end(), {6, 0, 1, 0, 1, 2});
    const std::vector<std::uint16_t> expected = {0, 0, 0, 0, 0, 0x7c00, 0, 0x03e0};
    if (ra2::read_frame(shp, pal, 0).pixels != expected)
        return 1;
    shp[16] = 0;
    shp.resize(32);
    shp.insert(shp.end(), {1, 0, 2});
    if (ra2::read_frame(shp, pal, 0).pixels != expected)
        return 2;
    for (unsigned n = 0; n < shp.size(); ++n) {
        try {
            ra2::read_frame({shp.begin(), shp.begin() + n}, pal, 0);
            return 3;
        } catch (const std::logic_error &) {
        }
    }
}
