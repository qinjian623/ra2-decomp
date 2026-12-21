// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::ddraw {
// SDL scales these logical surfaces independently of the host monitor.
inline constexpr int modes[][2] = {
    {640, 400},   {640, 480},   {800, 600},   {1024, 768},  {1152, 864},  {1280, 720},
    {1280, 800},  {1280, 960},  {1280, 1024}, {1366, 768},  {1440, 900},  {1600, 900},
    {1600, 1200}, {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1440}, {3840, 2160}};
}
