// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

int configure_engine_skirmish(bool test);

namespace ra2::trial {
struct StartSlot {
    int country = -1, color = -1, start = -1;
};
// The custom choices exist only in the generated offline skirmish rules.
bool configured_battle();
int start_point(int seat);
int opening_speed();
bool start_slot(int seat, StartSlot& out);
} // namespace ra2::trial
