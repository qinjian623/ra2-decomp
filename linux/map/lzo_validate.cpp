// SPDX-License-Identifier: GPL-3.0-or-later
// LZO block validation follows src/lzo1x_d.cpp. Copyright 2025 Electronic Arts Inc.;
// 2026 OpenTS and ra2-decomp contributors. EA's GPL Section 7 terms apply (COPYING.md).
#include "lzo_validate.h"

namespace ra2
{
namespace
{
struct InvalidBlock {};
}

// src/lzo1x_d.cpp assumes a trusted block and ignores the output capacity.
// Walk exactly its command stream before allowing a decode. Track byte counts
// instead of forming pointers for untrusted offsets. Each block starts with an
// empty dictionary and must end precisely at its declared packed length.
unsigned lzo_decoded_size(const unsigned char *src, unsigned size, unsigned limit) noexcept
try {
    if (!src || !limit || limit > 65536 || size > 128 * 1024)
        return 0;
    unsigned in = 0, out = 0;
    auto next = [&]() -> unsigned {
        if (in == size)
            throw InvalidBlock{};
        return src[in++];
    };
    auto literals = [&](unsigned n) {
        if (n > size - in || n > limit - out)
            throw InvalidBlock{};
        in += n;
        out += n;
    };
    auto length = [&](unsigned command, unsigned mask) {
        if (command & mask)
            return command & mask;
        unsigned n = mask;
        // At most 128 KiB of input, so even an all-zero run fits in unsigned.
        unsigned b;
        while ((b = next()) == 0)
            n += 255;
        return n + b;
    };

    enum { Start, AfterRun, AfterMatchBytes } state = Start;
    unsigned cmd = next();
    if (cmd > 17) {
        literals(cmd - 17);
        state = AfterRun;
        cmd = next();
    }
    for (;;) {
        unsigned distance, count, trailing = cmd & 3;
        if (cmd < 16 && state == Start) {
            literals(length(cmd, 15) + 3);
            state = AfterRun;
            cmd = next();
            continue;
        }
        if (cmd < 16) {
            distance = 1 + (cmd >> 2) + (next() << 2);
            if (state == AfterRun)
                distance += 0x800;
            count = state == AfterRun ? 3 : 2;
        } else if (cmd >= 64) {
            distance = 1 + ((cmd >> 2) & 7) + (next() << 3);
            count = 1 + (cmd >> 5);
        } else {
            count = length(cmd, cmd < 32 ? 7 : 31) + 2;
            auto lo = next();
            distance = (lo >> 2) + (next() << 6);
            trailing = lo & 3;
            if (cmd >= 32) {
                distance++;
            } else {
                distance += (cmd & 8) << 11;
                if (!distance) {
                    if (cmd != 17 || lo != 0 || in != size)
                        throw InvalidBlock{};
                    return out;
                }
                distance += 0x4000;
            }
        }
        if (distance > out || count > limit - out)
            throw InvalidBlock{};
        out += count;
        literals(trailing);
        state = trailing ? AfterMatchBytes : Start;
        cmd = next();
    }
} catch (const InvalidBlock &) {
    return 0;
}
} // namespace ra2
