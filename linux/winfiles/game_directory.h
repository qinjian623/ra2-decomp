// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::platform
{
// Call before startup. The directory becomes the working directory and the
// root of C:\ for game file operations. On failure errno and GetLastError are set.
bool set_game_directory(const char *directory);
} // namespace ra2::platform
