// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "frame.h"

namespace ra2
{
Bytes read_asset(const char *path);
Frame map_frame(const Bytes &data);
} // namespace ra2
