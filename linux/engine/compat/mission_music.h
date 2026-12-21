// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::trial {
// Only editable missions with a score action supply this player.
inline void (*mission_score)(int id) = nullptr;
}
