// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::bot {
// Both native workers inherit opposite ends of one unnamed AF_UNIX stream.
bool private_link(int fd);
// Call on both workers before replacing a game, then compare the new frame 0.
bool sync_reset(int fd, int seed);
// Exchange validated local orders immediately before Queue_AI executes them.
bool paired_frame(int fd, int remaining, bool& running);
// Compare simulation state, excluding each player's camera and exploration.
// Call after setup and at each decision boundary. nullptr means agreement.
const char* check_position(int fd);
} // namespace ra2::bot
