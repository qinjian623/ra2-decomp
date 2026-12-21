// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The engine is also linked into programs that do not run the generated skirmish.
extern bool (*TrialRandomMapDialog)(int);
extern bool TrialRandomMapRequested;

namespace ra2::trial {
// True only after the five numeric map choices have been published in the
// current setup directory. The parent process generates and imports the map.
bool skirmish_random(int current_limit);
} // namespace ra2::trial
