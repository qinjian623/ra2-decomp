// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

namespace ra2::game {
class LanSpeed {
    int pending = 0;
    int last = 4;
    char label[24]{};
    const char* notice = nullptr;
public:
    static int limit();  // Upper bound on simulation ticks per second.
    // The engine's smaller delay values are faster. Shift is allowed so
    // that typing '+' on a keyboard with a shared '=' key also works.
    static int adjustment(int key, bool control, bool alt)
    {
        if (control || alt) return 0;
        if (key == VK_OEM_PLUS || key == VK_ADD) return -1;
        if (key == VK_OEM_MINUS || key == VK_SUBTRACT) return 1;
        return 0;
    }
    bool receive(const MSG& msg);
    const char* update();
    static bool exercise(bool host);
};
} // namespace ra2::game
