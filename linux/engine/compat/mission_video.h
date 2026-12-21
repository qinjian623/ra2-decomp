// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class Surface;
namespace ra2::movie {
// Editable missions composite a separate Linux panel over the engine
// sidebar. Keep partial frames in this surface until the next transmission.
inline Surface* transmission = nullptr;
void open_next_transmission();
void finish_transmissions();
void play_cutscene(int id);
inline void (*cutscene)(int id) = nullptr;
}
