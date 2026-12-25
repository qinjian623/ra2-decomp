// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"
#include "radar.h"

class Surface;
class RGBClass;

namespace ra2::gpu::radar {

class Updates {
public:
    explicit Updates(bool collect);
    ~Updates();
    Updates(const Updates&) = delete;
    Updates& operator=(const Updates&) = delete;
    bool append(Surface& surface, const RGBClass* rgb, Geometry g, Tile tile);
private:
    void flush();
    Surface* surface_ = nullptr;
    Background queue_;
};

bool scale(Surface& dst, const RGBClass* rgb, int cells_w, int cells_h,
           float step_x, float step_y, float inv_area, Tile tile);

class Blips {
public:
    Blips(Surface* dest, Surface* background);
    ~Blips();
    Blips(const Blips&) = delete;
    Blips& operator=(const Blips&) = delete;
    void flush();
    void add(int x, int y, unsigned value) { overlay_.add(x, y, value); }
private:
    Surface* dest_;
    Surface* background_;
    Overlay overlay_;
};

bool plot(int x, int y, unsigned value);
void restore(Surface& dest, Surface& src, int x, int y, int width, int height);

} // namespace ra2::gpu::radar
