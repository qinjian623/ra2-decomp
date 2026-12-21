// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
class HouseClass;
namespace ra2::pixels { struct Canvas; }

namespace ra2::game {
// An unanswered ALLY event is a proposal, not a team change.
bool allied_with_player(const HouseClass* house);

// A local sidebar. Changes to the match go through the engine's ALLY event.
class LanDiplomacy {
    int pending[8]{};
    int pressed = -1;
    bool open = false;
    void choose(int seat);
public:
    static bool enabled();
    static const char* hint();
    bool receive(const MSG& msg);
    bool draw(pixels::Canvas canvas);
};
} // namespace ra2::game
