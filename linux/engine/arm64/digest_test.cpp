// SPDX-License-Identifier: GPL-3.0-or-later
#include "sha.h"
#include <array>
#include <cstdio>
#include <cstring>

// CCINIClass and MIX store exactly 20 bytes. Check the adjacent bytes too,
// including a second Result() on the same input for the cached case.
static bool check(const char *input, const char *expected)
{
    constexpr int size = 20;
    SHAEngine engine;
    engine.Hash(input, static_cast<int>(std::strlen(input)));
    for (int pass = 0; pass < 2; ++pass) {
        std::array<unsigned char, 48> actual;
        actual.fill(0xa5);
        auto reference = actual;
        std::memcpy(reference.data() + 4, expected, size);
        if (engine.Digest_Size() != size || engine.Result(actual.data() + 4) != size ||
            actual != reference) {
            std::fprintf(stderr, "Incorrect 20-byte digest or adjacent bytes on pass %d\n", pass);
            return false;
        }
    }
    return true;
}

int main()
{
    if (!check(SHA_SOURCE1, SHA_DIGEST1a) || !check(SHA_SOURCE2, SHA_DIGEST2a))
        return 1;
    std::puts("CCINI/MIX digest size, contents and adjacent bytes passed");
}
