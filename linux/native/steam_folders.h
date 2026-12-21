// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <filesystem>
#include <vector>

namespace ra2::game {
// Only registered Steam installations. Do not change the active game folder.
std::vector<std::filesystem::path> steam_folders();
} // namespace ra2::game
