// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::trial {
// Still consume every camera sample when the viewer pans away. Returning to
// the recorded view has to work with the clock paused or at end of file.
struct ReplayCamera {
    int x = 0, y = 0;
    bool valid = false, detached = false;
    bool sample(int center_x, int center_y)
    {
        x = center_x;
        y = center_y;
        valid = true;
        return !detached;
    }
};
inline ReplayCamera* replay_camera = nullptr;
} // namespace ra2::trial
