// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "fastmath.h"
#include "velocity.h"
#include <cfenv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>

extern "C" float atan_tab[];

namespace {
constexpr int count = 4097; // The next entry stores the step, not an angle.

bool check(float y, float x, float angle)
{
    if (x < 0) angle = M_PI - angle;
    if (y < 0) angle = -angle;
    const float actual = fastmath::atan2f(y, x);
    if (actual == angle && fastmath::atan2(y, x) == angle) return true;
    std::fprintf(stderr, "atan2(%g, %g) = %.9g, expected %.9g\n", y, x, actual, angle);
    return false;
}
}

int main()
{
    const float step = atan_tab[count];
    const float pole = M_PI / 2;
    std::feclearexcept(FE_ALL_EXCEPT);
    if (!(step > 0) || fastmath::atan2(0, 0) != 0) return 1;
    for (int sx : {-1, 1}) {
        for (int sy : {-1, 1}) {
            // Include the very last angle, then the first value outside the table.
            for (int i = 0; i < count; ++i) {
                if (!check(sy * (i + 0.25f) * step, sx, atan_tab[i])) return 1;
            }
            if (!check(sy * (count + 0.25f) * step, sx, pole) ||
                !check(sy, 0.0f, pole) ||
                !check(sy * std::numeric_limits<float>::max(), sx * 0.5f, pole)) return 1;

            // BulletClass::Draw_It requests yaw and pitch even when one
            // velocity component is nonzero only because of rounding.
            for (float dx : {1.e-9f, 1.e-12f, 1.e-15f}) {
                const float x = sx * dx, y = sy * 64.0f;
                if (!check(y, x, pole)) return 1;
                const TVelocity3D<double> horizontal(x, -y, 0);
                const TVelocity3D<double> vertical(x, 0, y);
                if (horizontal.Get_Yaw().As_Dir256() != DirType(sy * double(pole)).As_Dir256() ||
                    vertical.Get_Pitch().As_Dir256() != DirType(sy * double(pole)).As_Dir256()) {
                    std::fprintf(stderr, "Unexpected direction at x=%g, y=%g\n", x, y);
                    return 1;
                }
            }
        }
    }
    if (std::fetestexcept(FE_INVALID | FE_OVERFLOW | FE_DIVBYZERO)) {
        std::fputs("Unexpected floating-point exception in projectile angles\n", stderr);
        return 1;
    }
    std::puts("atan2: 4097 entries in four quadrants, extreme slopes and projectile yaw/pitch OK");
}
