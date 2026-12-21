// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "base_dialog.h"
#include "catalog.h"

namespace ra2::game {
// Add the destination to a new offline or network match. The Python launcher
// publishes the finished recording without replacing an existing file.
bool recording_available();
bool add_recording(std::vector<std::string>& args, bool record);

// On start, pass args to launch_trial. The launcher checks the stream,
// recorded settings and generated battlefield before it enters the game.
SetupResult replay_dialog(std::vector<std::string>& args, const Entries& maps, const std::string& field = {});
bool exercise_replay_dialog();
}
