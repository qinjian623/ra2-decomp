// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <sys/types.h>
#include <vector>

namespace ra2::files::detail {
struct Drive {
    dev_t device;
    std::string mount;
};

// The same drive can have several mounts, or none when its tray is empty.
std::vector<Drive> optical_drives(const char* sysfs, std::vector<Drive> mounts);
} // namespace ra2::files::detail
