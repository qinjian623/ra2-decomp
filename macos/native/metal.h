// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct SDL_Renderer;

namespace ra2::metal {
// Bind to the device SDL actually chose for this window. Reject renderers
// that would silently expand every RGB565 frame in software.
bool attach(SDL_Renderer* renderer);
const char* device_name();
void detach();
void hide_test_window();
bool testing();
}
