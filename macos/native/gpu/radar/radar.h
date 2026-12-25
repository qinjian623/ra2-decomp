// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>

namespace ra2::gpu::radar {

struct Format {
    unsigned red_left, red_right, green_left, green_right, blue_left, blue_right;
};
struct Geometry {
    int cells_w, cells_h;
    float step_x, step_y, inv_area;
    Format rgb;
};
struct Tile {
    int left, top, right, bottom;
    float x, y;
};
struct Sample {
    float x, y;
    unsigned pixel, first, stride;
};

// A cell changes two adjacent colors. The following resample can overlap
// earlier updates. Keep the last write to a pixel, with its own RGB window.
class Background {
public:
    bool add(int w, int h, Geometry geometry, Tile tile, const void* rgb);
    bool draw(void* dst, int pitch) const;
    void replay(void* dst, int pitch) const;
    bool empty() const { return samples_.empty(); }
private:
    Geometry geometry_{};
    int width_ = 0, height_ = 0;
    std::vector<unsigned> slots_;
    std::vector<Sample> samples_;
    std::vector<unsigned char> colors_;
};

constexpr unsigned terrain = 0x10000;
constexpr unsigned fog = 0x20000;
struct Pixel { unsigned index, value; };
class Overlay {
public:
    Overlay(int w, int h) : width_(w), height_(h) {}
    void add(int x, int y, unsigned value);
    bool draw(void* dst, int pitch, const void* src, int stride, unsigned half_mask) const;
    const std::vector<Pixel>& pixels() const { return pixels_; }
private:
    int width_, height_;
    std::vector<unsigned> slots_;
    std::vector<Pixel> pixels_;
};
} // namespace ra2::gpu::radar
