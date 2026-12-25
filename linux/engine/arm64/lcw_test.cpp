// SPDX-License-Identifier: GPL-3.0-or-later
#include "lcw.h"
#include <cstdio>
#include <cstdint>
#include <vector>

int main()
{
    using Bytes = std::vector<unsigned char>;
    int tested = 0;
    for (const int size : {1, 2, 3, 4, 10, 11, 62, 63, 64, 65, 66, 127,
                           255, 8192, 32768, 65535, 65536, 131073}) {
        for (int pattern = 0; pattern < 5; ++pattern) {
            Bytes input(size), output(size), packed(size * 2 + 1);
            std::uint32_t random = 0x4567;
            for (int i = 0; i < size; ++i) {
                random = 1664525u * random + 1013904223u;
                switch (pattern) {
                    case 0: input[i] = 0; break;
                    case 1: input[i] = i % 3; break;
                    case 2: input[i] = i % 251; break;
                    case 3: input[i] = random >> 24; break;
                    case 4: input[i] = (i & 127) < 90 ? 0xff : random >> 24; break;
                }
            }
            const int count = LCW_Comp(input.data(), packed.data(), size);
            if (count <= 0 || count > int(packed.size()) ||
                (pattern == 0 && size > 10 && count >= size) ||
                LCW_Uncomp(packed.data(), output.data(), size, count) != size ||
                input != output) {
                std::fprintf(stderr, "LCW mismatch at size %d, pattern %d, packed %d\n",
                             size, pattern, count);
                return 1;
            }
            ++tested;
        }
    }
    std::printf("LCW round trips passed: %d\n", tested);
}
