// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include "ra2_ddraw.h"

namespace ra2::window {
// A new texture always receives a complete copy, even after a device reset.
bool upload_frame(SDL_Renderer* renderer, SDL_Texture*& texture, int width, int height,
                  const void* pixels, int pitch, const Ra2Region* regions, int count);
const char* gl_device(SDL_Renderer* renderer);
}
