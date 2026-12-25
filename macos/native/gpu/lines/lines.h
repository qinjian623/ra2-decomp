// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "terrain/terrain.h"

namespace ra2::gpu::lines {

struct RGB { int r, g, b; };
struct Format { int rl, rr, gl, gr, bl, br; };

// Endpoints are clipped and ordered by the existing DSurface routines.
// Pointer arguments identify the start of that line, not the allocation.
struct Line {
    void* start;
    int byte_pitch, dx, dy;
    Format format;
    terrain::Ring alpha{}, depth{};
    int z = 0, dz = 0;
};

bool glow(const Line&, int strength, bool write_depth);
bool multiply(const Line&, RGB);
bool trail(const Line&, RGB, int inverse_alpha);
bool shade(const Line&, unsigned color, bool write_depth);
bool antialias(const Line&, RGB, bool write_depth, int channels, float intensity, const int* table);
bool gradient(const Line&, RGB start, RGB end, float& step, float& position);
bool mask(const Line&, unsigned color, bool on_zero, const bool* pattern = nullptr,
          int offset = 0, int step = 1);

inline bool submitted(bool encoded)
{
    if (!encoded) fallback(Family::effects);
    return encoded && !verifying();
}

} // namespace ra2::gpu::lines
