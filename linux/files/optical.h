// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <string>

namespace ra2::files {
// The engine enumerates drives once at startup, before main. Assign a
// stable drive letter to optical devices and mounted discs, starting at D.
std::size_t optical_count();
bool optical_drive(char drive);
bool optical_path(const char* path);
int open_optical(char drive);
std::string volume_label(int fd);
} // namespace ra2::files
