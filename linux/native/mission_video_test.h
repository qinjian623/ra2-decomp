// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "globals.h"
#include "input_events.h"
#include "scenario.h"
#include "session.h"
#include <cstdio>
#include <string_view>

namespace ra2::trial {
// Use real SDL events while a transmission is visible. Action 117 keeps
// the simulation frame fixed, so count panel updates separately.
struct TransmissionExercise {
    std::string_view command;
    int updates = 0, check_input = -1;
    bool loading = false;

    bool input(bool playing, bool paused, int saved)
    {
        using events::push_key;
        if (check_input >= 0 && Frame >= check_input) {
            if (Scen->IsInputLocked) return false;
            std::printf("ra2: transmission controls restored at frame %d\n", Frame);
            check_input = -1;
        }
        if (!playing) {
            if (!updates) return true;
            std::printf("ra2: transmission ended at frame %d, holds %d, updates %d\n",
                        Frame, Scen->HoldCount, updates);
            updates = 0;
            if (!loading) return true;
            loading = false;
            if (!paused || Frame != saved || Scen->HoldCount) return false;
            // Session::Resume locks the mouse through frame + 3.
            check_input = saved + 4;
            return push_key(SDL_SCANCODE_SPACE);
        }
        switch (++updates) {
        case 1:
            std::printf("ra2: transmission began at frame %d, holds %d, messages %d\n",
                        Frame, Scen->HoldCount, Session.Messages.Num_Messages());
            return push_key(SDL_SCANCODE_M);
        case 2: return push_key(SDL_SCANCODE_F11);
        case 3:
            if (command == "skip") return push_key(SDL_SCANCODE_ESCAPE);
            if (command == "pause") return push_key(SDL_SCANCODE_SPACE);
            if (command == "save") return push_key(SDL_SCANCODE_F5);
            break;
        case 4:
            if (command == "save") {
                loading = true;
                return saved == Frame && push_key(SDL_SCANCODE_F9);
            }
            break;
        case 10:
            if (command == "pause") return paused && push_key(SDL_SCANCODE_SPACE);
            break;
        }
        return true;
    }
};
} // namespace ra2::trial
