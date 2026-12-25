// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>

namespace ra2::window {
#ifdef __APPLE__
using PresentProbe = void (*)(void*, unsigned long long);
void set_present_probe(PresentProbe probe, void* object);
#endif
// Return the composed game frame at the logical resolution, in RGB565.
bool capture_frame(std::vector<unsigned short>& pixels, int& width, int& height);
}
