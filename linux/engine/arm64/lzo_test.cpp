// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "lzopipe.h"
#include "lzostraw.h"
#include "xpipe.h"
#include "xstraw.h"
#include <vector>
#include <cstdio>

int main()
{
    // A short write, then complete blocks and a tail exercise all three
    // dictionary allocations used for map and preview compression.
    constexpr int n = 3 * 8192 + 149;
    std::vector<unsigned char> input(n), output(n), packed(2 * n), copy(2 * n);
    unsigned seed = 7;
    for (auto &byte : input) {
        seed = 1664525u * seed + 1013904223u;
        byte = seed >> 24;
    }
    BufferPipe destination(packed.data(), int(packed.size()));
    LZOPipe compressor(LZOPipe::COMPRESS);
    compressor.Put_To(&destination);
    int written = compressor.Put(input.data(), 13);
    written += compressor.Put(input.data() + 13, n - 13);
    written += compressor.Flush();
    if (written <= 0 || written > int(packed.size())) return 1;

    BufferStraw source(input.data(), n);
    LZOStraw reader(LZOStraw::COMPRESS);
    reader.Get_From(&source);
    if (reader.Get(copy.data(), int(copy.size())) != written || copy != packed) return 2;

    BufferStraw encoded(packed.data(), written);
    LZOStraw decoder(LZOStraw::DECOMPRESS);
    decoder.Get_From(&encoded);
    if (decoder.Get(output.data(), n) != n || output != input) return 3;
    std::puts("LZO map and preview compression passed");
}
