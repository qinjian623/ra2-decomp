// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
enum class LanOptionsResult { applied, back, leave, error };

// Change the next LAN game's addresses in this process and its children.
LanOptionsResult lan_options();
bool exercise_lan_options();
}
