// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>
#include "ra2_ddraw.h"

namespace ra2::bot {
// The Python client supplies a private encoder pipe. No direct file access.
class Capture {
    int fd = -1;
    int selected = 0;
    bool fresh = false;
    std::vector<unsigned char> pixels;
    static int present(void*, const void*, int, int, int, const Ra2Region*, int);

public:
    bool attach(int pipe);
    void follow(int home, const std::string& name);
    bool write_frame();
    ~Capture();
};
} // namespace ra2::bot
