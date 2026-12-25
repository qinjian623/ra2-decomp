// SPDX-License-Identifier: GPL-3.0-or-later
#include <sys/sysctl.h>
#include <initializer_list>

// This legacy function reports MHz for the hardware profile. Apple Silicon's
// counter measures elapsed time, not CPU cycles. Report unknown (as the game
// does for an unavailable timer) if macOS doesn't publish a clock rate.
int Get_RDTSC_CPU_Speed()
{
    for (const char *name : {"hw.cpufrequency_max", "hw.cpufrequency"}) {
        std::uint64_t hz = 0;
        std::size_t size = sizeof(hz);
        if (sysctlbyname(name, &hz, &size, nullptr, 0) == 0 && hz != 0)
            return static_cast<int>(hz / 1000000);
    }
    return 0;
}
