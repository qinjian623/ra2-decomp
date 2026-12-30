// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::bot {
// Both native workers inherit opposite ends of one unnamed AF_UNIX stream.
bool private_link(int fd);
// Call on both workers before replacing a game, then compare the new frame 0.
bool sync_reset(int fd, int seed);
// Recheck pending orders after the logic tick, before Queue_AI executes them.
// A negative fd selects solo play. Paired workers also exchange their orders.
bool battle_frame(int fd, int remaining, bool& running);
// Compare simulation state, excluding each player's camera and exploration.
// Call after setup and at each decision boundary. nullptr means agreement.
const char* check_position(int fd);
} // namespace ra2::bot
