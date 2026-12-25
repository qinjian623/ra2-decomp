// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"
#include "rect.h"

class Surface;

namespace ra2::gpu::backdrop {
bool scale(Surface& out, Surface& source, const Rect& panel, int fw, int fh, int rim);
}
