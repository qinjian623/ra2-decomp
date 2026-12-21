// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
// These IDs, shared with trial_record.EXAMPLES, are independent of where
// the user unpacked the bundle. Keep them stable for saves and replays.
struct ExampleMission {
    const char* id;
    const char* title;
    const char* objective;
};
inline constexpr ExampleMission examples[] = {
    {"training", "Outpost training", "Train an infantry unit"},
    {"outpost", "Hold the outpost", "Repel two attacks"},
    {"sentry", "Power at the crossing", "Capture the power plant"},
    {"harbour", "Harbour watch", "Defend the harbour"},
    {"escort", "Courier run", "Take the left scout to the ore field"},
    {"relief", "Relief stations", "Capture all three stations"}
};
}
