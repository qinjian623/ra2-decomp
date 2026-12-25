// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::gpu {
// Collect a small histogram of call sites that caused real CPU waits.
// The diagnostic is off even for ordinary --metal-stats runs.
void trace_waits();
}
