// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::ai {
struct Vision;
bool private_link(int fd);
bool paired_frame(int fd, int remaining, bool& running);
// Returns a public error code or nullptr if these game facts agree.
const char* check_position(int fd, const Vision& vision);
} // namespace ra2::ai
