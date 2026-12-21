// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "rect.h"

class Surface;
class ConvertClass;
class SHPStruct;

namespace ra2::game {
bool fit_menu_panel(Surface& out, ConvertClass& palette, const SHPStruct* art,
                    const Rect& area, const Rect& panel, bool strip);
}
