// SPDX-License-Identifier: GPL-3.0-or-later
// Encode the same LCW commands accepted by the staged game's LCW_Uncomp.
// Positions in the stream are byte offsets, never native addresses.
#include "lcw.h"

int LCW_Comp(void const *source, void *dest, int size)
{
    if (!source || !dest || size <= 0) return 0;
    auto *input = static_cast<unsigned char const *>(source);
    auto *out = static_cast<unsigned char *>(dest);
    auto *start = out;
    const auto word = [&](unsigned n) {
        *out++ = static_cast<unsigned char>(n);
        *out++ = static_cast<unsigned char>(n >> 8);
    };

    // Most blocks contain at most a few KiB. Remember the most recent
    // position for a three-byte prefix. A collision can only shorten a match.
    int positions[4096] = {};
    unsigned char *literals = nullptr;
    for (int pos = 0; pos < size;) {
        const int left = size - pos;
        const int limit = left > 65535 ? 65535 : left;
        int match = -1;
        int length = 0;
        if (left >= 3) {
            const auto hash = (input[pos] * 251u + input[pos + 1] * 31u + input[pos + 2]) & 4095;
            match = positions[hash] - 1;
            positions[hash] = pos + 1;
            if (match >= 0) {
                while (length < limit && input[pos + length] == input[match + length]) ++length;
            }
        }

        if (length >= 3 && pos - match <= 0xfff && (length <= 10 || match > 65535)) {
            const int distance = pos - match;
            if (length > 10) length = 10;
            *out++ = static_cast<unsigned char>(((length - 3) << 4) | (distance >> 8));
            *out++ = static_cast<unsigned char>(distance);
        } else if (length >= 65 && match == pos - 1) {
            *out++ = 0xfe;
            word(length);
            *out++ = input[pos];
        } else if (length >= 4 && match <= 65535) {
            if (length <= 64) {
                *out++ = static_cast<unsigned char>(0xc0 | (length - 3));
            } else {
                *out++ = 0xff;
                word(length);
            }
            word(match);
        } else {
            if (!literals || *literals == 0xbf) {
                literals = out++;
                *literals = 0x80;
            }
            ++*literals;
            *out++ = input[pos++];
            continue;
        }
        pos += length;
        literals = nullptr;
    }
    *out++ = 0x80;
    return static_cast<int>(out - start);
}
