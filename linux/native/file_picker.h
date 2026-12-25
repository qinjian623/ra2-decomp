// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "base_dialog.h"
#include "catalog.h"

namespace ra2::game {
// Never change the game's current directory. On success return an absolute path.
SetupResult pick_file(FileKind kind, std::string& path);
// First launch only. A successful choice becomes the active game directory.
SetupResult pick_installation();
const char* source_option(FileKind kind);
std::string file_argument(const std::string& name);
bool exercise_file_picker();
}
