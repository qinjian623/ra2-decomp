// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::gpu::wave {

struct Target {
    unsigned short* pixels;
    int width, height, pitch;
    const unsigned short* depth;
    int depth_count, depth_stride, depth_origin;
    int scroll;
};

struct Point { int x, y; };
struct Edge { int x, dx, dy, first, end; };

// A laser/sonic beam has six vertices. A magnetic beam has four.
struct Outline {
    int base_y = 0, count = 0;
    int min_x = 0, max_x = 0;
    int left = 0, total = 0;
    Edge edges[6]{};
};

enum class Mode { sonic, magnetic, laser };
struct Beam {
    Mode mode;
    int x_offset, y_offset;
    int center_x, center_y;
    int clip_x, clip_y, clip_w, clip_h;
    int tactical_y, z_height, phase;
    const short* sine;
    int sine_length;
    const int* shifts;
    const int* strengths;
};

struct Blast {
    const void* indices;
    const int* lut;
    int width, height;
    int color_x, color_y;
    int depth_x, depth_y;
    int depth;
};

bool outline(Outline& out, const Point* points, int count);
bool paint(const Target& target, const Outline& outline, const Beam& beam);
bool blast(const Target& target, const Blast& blast);
bool displacement(void* data, int frame, double phase_speed, double first, double last);

} // namespace ra2::gpu::wave
