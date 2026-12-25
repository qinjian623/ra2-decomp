// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <fcntl.h>

namespace ra2::files {
#ifdef __APPLE__
inline constexpr int dir_flags = O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY;
#else
inline constexpr int dir_flags = O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_PATH;
#endif

// A private file that remains valid until the last descriptor or view closes.
int anonymous_file(const char *name);
} // namespace ra2::files
