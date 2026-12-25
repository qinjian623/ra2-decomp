// SPDX-License-Identifier: GPL-3.0-or-later
// In-memory reference for the staged WaveClass and IonBlastClass draws.
#include "always.h"
#include "fastmath.h"
#include "polygon.h"
#include "metal_batch.h"
#include "wave/wave.h"
#include <cstdio>
#include <cstring>

namespace {
namespace gpu = ra2::gpu;
namespace fx = gpu::wave;
using Pixel = unsigned short;
constexpr unsigned family = unsigned(gpu::Family::effects);
constexpr int area = 512 * 256;
constexpr double speed = (512.0 + 57.0) * 0.0125;

int code(int y) {
    if (!y) return 0;
    int index = 1;
    for (int i = 1; i < y; ++i) index += 8 * i;
    return index + 3 * y;
}

void table(signed char* data, int frame, double first, double last) {
    std::memset(data, -1, area);
    signed char* center = data + 128 * 512 + 256;
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x <= 255; ++x) {
            double d = fastmath::sqrt(x * x + y * y * 4);
            if (d < first || d > last) continue;
            double s = fastmath::sin((d - frame * speed + 38.0) * 0.11);
            int height = int((s * 3.5 + 3.0) / (d / 51.0 + 1.0) + 0.5);
            signed char value = (signed char)code(height);
            center[y * 512 + x] = center[y * 512 - x] = value;
            center[-y * 512 + x] = center[-y * 512 - x] = value;
        }
    }
}

bool fields(signed char* masks) {
    double first = -57, last = 0;
    gpu::set_verify(false);
    const auto before = gpu::stats();
    for (int frame = 0; frame < 80; ++frame) {
        if (!fx::displacement(masks + frame * area, frame, speed, first, last)) return false;
        if (256.0 - speed > last) last += speed;
        first += speed * 1.2;
        if (first > last) first = last;
    }
    gpu::sync();
    if (gpu::stats().submits != before.submits + 1) return false;
    signed char expected[area];
    first = -57; last = 0;
    int mismatches = 0;
    for (int frame = 0; frame < 80; ++frame) {
        table(expected, frame, first, last);
        for (int i = 0; i < area; ++i) {
            if (expected[i] == masks[frame * area + i]) continue;
            if (++mismatches <= 12)
                std::fprintf(stderr, "field %d x=%d y=%d expected=%d got=%d\n", frame, i % 512, i / 512,
                             expected[i], masks[frame * area + i]);
        }
        if (256.0 - speed > last) last += speed;
        first += speed * 1.2;
        if (first > last) first = last;
    }
    std::printf("Blast masks: 80 frames, %d differing bytes\n", mismatches);
    return !mismatches;
}

constexpr int pitch = 304, width = 281, height = 205, length = pitch * height;

void reset(const fx::Target& t) {
    for (int i = 0; i < length; ++i) t.pixels[i] = Pixel(i * 1937u + 0x21ad);
}

int depth_index(const fx::Target& t, int x, int y) {
    return (t.depth_origin + t.depth_stride * y + x + t.depth_count) % t.depth_count;
}

bool blasts(fx::Target t, const signed char* masks) {
    int lut[289]{};
    for (int i = 1; i <= 7; ++i) lut[code(i)] = i * pitch * 2;
    for (int frame = 0; frame < 80; ++frame) {
        reset(t);
        t.depth_origin = frame & 1 ? (height - 83) * pitch + 117 : 0;
        const auto* field = masks + frame * area + 512 * 31 + 112;
        const fx::Blast b{field, lut, 248, 150, 13, 17, 8, 10, 32741};
        gpu::Verify verify;
        if (!fx::blast(t, b)) return false;
        for (int y = 0; y < b.height; ++y) {
            for (int x = 0; x < b.width; ++x) {
                const int i = field[y * 512 + x];
                auto* pixel = t.pixels + (y + b.color_y) * pitch + x + b.color_x;
                if (i > 0 && t.depth[depth_index(t, x + b.depth_x, y + b.depth_y)] > b.depth - y)
                    *pixel = pixel[lut[i]];
            }
        }
    }
    return true;
}

Pixel beam_pixel(const fx::Beam& b, const Pixel* pixel, int x, int y) {
    int strength = b.phase;
    if (b.mode != fx::Mode::laser) {
        int u = x - b.center_x, v = y - b.center_y;
        int radius = int(fastmath::sqrt(u * u + v * v));
        int amplitude = std::abs(b.sine[b.phase + radius]);
        if (b.mode == fx::Mode::magnetic && amplitude >= 9) amplitude = 9;
        pixel += b.shifts[amplitude];
        strength = b.strengths[amplitude];
    }
    int r = (static_cast<unsigned char>((*pixel >> 11) << 3));
    int g = (static_cast<unsigned char>((*pixel >> 5) << 2));
    int blue = static_cast<unsigned char>(*pixel << 3);
    if (b.mode == fx::Mode::sonic) {
        g += (g * strength) >> 8;
        blue += (blue * strength) >> 8;
    } else if (b.mode == fx::Mode::magnetic) {
        r += (r * (strength / 2)) >> 8;
        blue += (blue * strength * 4) >> 8;
    } else {
        r += (strength * 64) >> 8;
        blue += (strength * 96) >> 8;
    }
    return Pixel(((MIN(r, 255) >> 3) << 11) | ((MIN(g, 255) >> 2) << 5) | (MIN(blue, 255) >> 3));
}

void beam_cpu(const fx::Target& t, const fx::Beam& b, const PolygonRasterStruct& raster) {
    int first = b.y_offset + b.tactical_y + raster.BaseY;
    int last = MIN(raster.Count + first - 1, b.clip_y + b.clip_h);
    const bool contiguous = depth_index(t, 0, first - b.tactical_y) + t.width +
                            t.depth_stride * (last - first + 1) < t.depth_count;
    const bool laser = b.mode == fx::Mode::laser;
    const int guard = contiguous ? (laser ? 0 : 3) : 2;
    const bool reverse = !laser && b.shifts[2] < 0;
    int direction = reverse ? -1 : 1;
    int depth = t.scroll - b.z_height - (reverse ? last : first) - 2;
    for (int y = reverse ? last : first; y >= first && y <= last; y += direction) {
        if (y >= b.clip_y + guard && y <= b.clip_y + b.clip_h - guard) {
            const auto& row = raster.Points[y - first];
            int left = MAX(row.X + b.x_offset, b.clip_x + guard);
            int right = MIN(row.Y + b.x_offset, b.clip_x + b.clip_w - guard);
            for (int x = reverse ? right : left; x >= left && x <= right; x += direction) {
                if (t.depth[depth_index(t, x, y - b.tactical_y)] > Pixel(depth)) {
                    Pixel* px = t.pixels + y * pitch + x;
                    *px = beam_pixel(b, px, x, y);
                }
            }
        } else if (!contiguous && laser) {
            continue;
        }
        depth -= direction;
    }
}

bool beams(fx::Target t) {
    short sonic[500], magnetic[496];
    int strengths[13], shifts[13];
    for (int i = 0; i < 13; ++i) strengths[i] = 110 + 8 * i;
    for (int i = 0; i < 500; ++i) sonic[i] = short(fastmath::sin(i * 0.125) * 12 + 0.49);
    for (int i = 0; i < 496; ++i) magnetic[i] = short(fastmath::sin(i * 0.1) * 12 + 0.49);
    const int steps[8]{-pitch, 1 - pitch, 1, pitch + 1, pitch, pitch - 1, -1, -1 - pitch};
    struct Shape { int count; fx::Point v[6]; };
    const Shape shapes[]{
        {4, {{32, 4}, {203, 4}, {177, 116}, {8, 116}}},
        {4, {{140, 0}, {33, 47}, {138, 128}, {260, 70}}},
        {6, {{21, 20}, {101, 2}, {250, 28}, {172, 103}, {128, 118}, {56, 97}}},
        {6, {{7, 3}, {7, 122}, {151, 126}, {263, 127}, {256, 7}, {177, 3}}},
    };
    for (const auto& shape : shapes) {
        fx::Outline out;
        if (!fx::outline(out, shape.v, shape.count)) return false;
        PolygonShapeStruct polygon;
        Point2D vertices[6];
        polygon.Count = shape.count;
        polygon.Vertices = vertices;
        for (int i = 0; i < shape.count; ++i) vertices[i] = Point2D(shape.v[i].x, shape.v[i].y);
        PolygonRasterStruct raster;
        Rasterize_Polygon(polygon, raster);
        if (!raster.Points || raster.BaseY != out.base_y || raster.Count != out.count) return false;
        for (int wrap = 0; wrap < 2; ++wrap) {
            t.depth_origin = wrap ? (height - 82) * pitch + 157 : 0;
            for (auto mode : {fx::Mode::sonic, fx::Mode::magnetic, fx::Mode::laser}) {
                for (int direction = 0; direction < (mode == fx::Mode::laser ? 1 : 8); ++direction) {
                    for (int a = 0; a < 13; ++a)
                        shifts[a] = steps[direction] * (a < 2 ? 0 : (a < 7 ? 1 : a < 10 ? 2 : 3));
                    const auto* sine = mode == fx::Mode::magnetic ? magnetic : sonic;
                    fx::Beam b{mode, 4, 3, 67, 39, 23, 19, 215, 110, 7, 11, 96,
                               sine, mode == fx::Mode::magnetic ? 496 : 500, shifts, strengths};
                    reset(t);
                    const auto before = gpu::stats();
                    {
                        gpu::Verify verify;
                        if (!fx::paint(t, out, b)) return false;
                        beam_cpu(t, b, raster);
                    }
                    if (gpu::stats().mismatches[family] != before.mismatches[family])
                        std::fprintf(stderr, "beam mismatch shape=%td wrap=%d mode=%d direction=%d\n",
                                     &shape - shapes, wrap, int(mode), direction);
                }
            }
        }
        delete[] raster.Points;
    }
    return true;
}

bool run() {
    auto* masks = static_cast<signed char*>(gpu::allocate(80 * area));
    auto* dst = static_cast<Pixel*>(gpu::allocate(length * sizeof(Pixel)));
    auto* depth = static_cast<Pixel*>(gpu::allocate(length * sizeof(Pixel)));
    if (!masks || !dst || !depth) return false;
    for (int i = 0; i < length; ++i)
        depth[i] = i % 7 == 0 ? 0xffff : i % 11 == 0 ? 0 : Pixel(32607 + (i * 13) % 209);
    const fx::Target target{dst, width, height, pitch, depth, length, pitch, 0, 32768};
    bool ok = fields(masks);
    gpu::set_verify(true);
    ok = blasts(target, masks) && ok;
    ok = beams(target) && ok;
    gpu::set_verify(false);
    gpu::release(masks);
    gpu::release(dst);
    gpu::release(depth);
    const auto c = gpu::stats();
    return ok && c.calls[family] == 296 && c.comparisons[family] == 216 &&
           !c.mismatches[family] && !c.fallbacks[family] && !c.errors;
}
} // namespace

int main() {
    if (!gpu::start()) return 77;
    const bool ok = run();
    gpu::report();
    gpu::stop();
    return ok ? 0 : 1;
}
