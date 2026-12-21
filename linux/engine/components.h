// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

namespace ra2 {
class EngineComponents {
    DWORD cookie = 0;
public:
    EngineComponents();
    ~EngineComponents();
    EngineComponents(const EngineComponents&) = delete;
    EngineComponents& operator=(const EngineComponents&) = delete;
    explicit operator bool() const { return cookie != 0; }
};
} // namespace ra2
