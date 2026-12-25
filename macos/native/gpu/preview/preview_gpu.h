// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"
#include <vector>

class Surface;
class LZOStraw;
class LZOPipe;

namespace ra2::gpu::preview {

// Return false when the caller should use the original CPU operation.
// read_rgb additionally reports a short compressed input via complete.
bool read_rgb(Surface&, LZOStraw&, bool& complete);
bool write_rgb(Surface&, LZOPipe&, int& total);
bool read_indexed(Surface&, const unsigned short* palette, int colors, const unsigned char* indices);
bool histogram(Surface&, int* counts);
bool nearest(Surface&, const unsigned short* palette, int colors, unsigned char* indices);

// Three-plane PCX keeps R, G and B side by side on every scanline. The
// game's RLE codec reads or writes each row of this shared buffer directly.
class Planes {
public:
    Planes(Surface&, int plane_width);
    ~Planes();
    Planes(const Planes&) = delete;
    Planes& operator=(const Planes&) = delete;
    explicit operator bool() const { return data != nullptr; }
    unsigned char* row(int y) const { return data + y * pitch * 3; }
    bool from_surface();
    void to_surface();

private:
    Surface& surface;
    int pitch;
    unsigned char* data = nullptr;
};

// Iteration over map objects stays in the game. After deciding which cell
// wins each destination, compose its pair of pixels in one dispatch.
class Grid {
public:
    explicit Grid(Surface&);
    bool active() const { return !cells.empty(); }
    void add(int x, int y, unsigned pair, unsigned radar, int level, bool ore);
    void draw();

private:
    struct Sample {
        unsigned pair = 0, radar = 0;
        int level = -1, ore = 0;
    };
    Surface& surface;
    std::vector<Sample> cells;
};

} // namespace ra2::gpu::preview
