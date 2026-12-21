// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include "window.h"

namespace ra2::events {
template<typename Point>
bool push_click(Point p, Uint8 which = SDL_BUTTON_LEFT)
{
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.button = which;
    button.button.down = true;
    button.button.clicks = 1;
    // SDL uses the source window ID to convert scaled events back to game coordinates.
    int count = 0;
    auto windows = SDL_GetWindows(&count);
    if (windows && count == 1) button.button.windowID = SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    if (!button.button.windowID) return false;
    if (!ra2::window::to_window(p.x, p.y, &button.button.x, &button.button.y)) return false;
    if (!SDL_PushEvent(&button)) return false;
    button.type = SDL_EVENT_MOUSE_BUTTON_UP;
    button.button.down = false;
    return SDL_PushEvent(&button);
}

inline bool push_key_state(SDL_Scancode scan, bool down, SDL_Keymod mods = 0)
{
    SDL_Event e{};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = scan;
    e.key.mod = mods;
    e.key.down = down;
    return SDL_PushEvent(&e);
}

inline bool push_group(SDL_Scancode number, SDL_Scancode modifier, SDL_Keymod held)
{
    return push_key_state(modifier, true, held) && push_key_state(number, true, held) &&
           push_key_state(modifier, false) && push_key_state(number, false);
}

inline bool push_key(SDL_Scancode scan)
{
    return push_key_state(scan, true) && push_key_state(scan, false);
}
} // namespace ra2::events
