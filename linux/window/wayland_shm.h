// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include <memory>

namespace ra2::window::wayland {
// SDL continues to manage the shell, input, fullscreen, and window lifetime.
// Screen owns its software renderer. Close it before destroying the window.
class Screen {
public:
    Screen();
    ~Screen();
    SDL_Renderer* open(SDL_Window* window, int width, int height);
    SDL_Renderer* resize(int width, int height);
    explicit operator bool() const { return bool(state); }
    bool show(bool& pending);
    bool from_window(float x, float y, float* px, float* py) const;
    bool to_window(float x, float y, float* px, float* py) const;
    void close();

private:
    struct State;
    std::unique_ptr<State> state;
};
} // namespace ra2::window::wayland
