// SPDX-License-Identifier: GPL-3.0-or-later
#include "random.h"
#include <cstdio>

// Sampled with VC6 SP3 /O2 /Gr /GR /MT. Check both Random2 table indices
// before and after wraparound, plus a second complete cycle.
template<class Generator>
bool check(const char *name, const int (&expected)[9])
{
    Generator generator(1);
    constexpr int indices[] = {0, 1, 2, 3, 146, 147, 249, 250, 500};
    int next = 0;
    for (int i = 0; i < 9; ++i) {
        while (next < indices[i]) {
            generator();
            ++next;
        }
        int actual = generator();
        if (actual != expected[i]) {
            std::fprintf(stderr, "%s[%d]: got %d, expected %d\n",
                         name, next, actual, expected[i]);
            return false;
        }
        ++next;
    }

    Generator reversed(1), normal(1);
    if (normal(5, 5) != 5) return false;
    for (int i = 0; i < 1024; ++i) {
        int v = normal(-3, 7);
        if (v < -3 || v > 7 || reversed(7, -3) != v) {
            std::fprintf(stderr, "%s: range mismatch at %d\n", name, i);
            return false;
        }
    }
    return true;
}

int main()
{
    bool ok = check<RandomClass>("RandomClass",
        {29087, 8108, 24697, 6886, 7199, 5748, 6568, 14589, 19265});
    ok &= check<Random2Class>("Random2Class",
        {2025287381, 660436142, -630998735, -1393837358, -1190941496,
         1561633008, 2090924202, 1092324597, 474766710});
    ok &= check<Random3Class>("Random3Class",
        {-195043165, 2128042508, -1493120818, -1626637845, -698240303,
         631492133, 1868701209, 104261338, -1489241497});
    return ok ? 0 : 1;
}
