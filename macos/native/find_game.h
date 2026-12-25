// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>

namespace ra2::mac {
using Picker = std::filesystem::path (*)(bool retry);
std::filesystem::path choose_game(bool retry);
enum class Selection { ready, missing, cancelled };

// Select the read-only data directory before initializing the engine.
// Pass no picker for command line checks or automated tests.
Selection find_game(const std::filesystem::path& resources, Picker picker, bool force_picker);
}
