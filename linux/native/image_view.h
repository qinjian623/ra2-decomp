// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
// Theater extensions are shared with terrain tiles. Only offer valid SHP
// sheets in the picker and the mounted image catalog.
bool is_theater_image(const char* name);
int image_view(const char* name, bool self_test, const char* palette = nullptr);
} // namespace ra2::game
