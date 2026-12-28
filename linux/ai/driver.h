// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::ai {
// Run a private, offline generated base trial. Never attaches to an active game.
int run(bool labels);
int run_pair(bool labels, const char* seat, const char* descriptor, const char* seed);
}
