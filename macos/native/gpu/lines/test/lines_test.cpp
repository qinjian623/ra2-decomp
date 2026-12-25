// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real DSurface draw methods without a desktop or game files.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "always.h"
#include "abuffer.h"
#include "bsurface.h"
#include "dsurface.h"
#include "zbuffer.h"
#include "metal_batch.h"

namespace {
namespace gpu = ra2::gpu;
constexpr unsigned family = unsigned(gpu::Family::effects);
constexpr int width = 127, height = 83;

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Line test %d: %s\n", __LINE__, #condition); \
    gpu::report(); std::abort(); } } while (false)

// Keep the actual DSurface algorithms, supplying padded pixels in place of
// the DirectDraw window. In CPU mode BSurface owns an ordinary byte buffer.
class Canvas final : public DSurface {
    BSurface storage{width + 11, height, 2};
public:
    Canvas() {
        Width = width; Height = height;
        RedLeft = 3; RedRight = 11;
        GreenLeft = 2; GreenRight = 5;
        BlueLeft = 3; BlueRight = 0;
    }
    void* Lock(Point2D p = Point2D(0, 0)) const override { return storage.Lock(p); }
    bool Unlock() const override { return storage.Unlock(); }
    int Stride() const override { return storage.Stride(); }
    int Bytes_Per_Pixel() const override { return 2; }
};

struct Trace {
    std::vector<unsigned short> samples;
    std::vector<int> returns;
    std::vector<float> phases;
    void capture(Surface& s) {
        auto* p = static_cast<unsigned short*>(s.Lock());
        samples.insert(samples.end(), p, p + s.Get_Height() * s.Stride() / 2);
        s.Unlock();
    }
    bool operator==(const Trace& other) const {
        return samples == other.samples && returns == other.returns && phases == other.phases;
    }
};

Trace render()
{
    Canvas target;
    Rect clip = target.Get_Rect();
    ABuffer a(clip);
    ZBuffer z(clip);
    AlphaBuffer = &a;
    DepthBuffer = &z;
    bool dash[16] = {1, 0, 1, 1, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0};
    Trace result;
    for (int pass = 0; pass < 3; ++pass) {
        if (pass) {
            a.Pan(-37, -17, 127);
            z.Pan(-37, -17, 65535);
        }
        if (pass == 2) {
            a.Bounds.Y = z.Bounds.Y = 2;
            clip = Rect(0, 3, width, height - 6);
        }
        auto* color = static_cast<unsigned short*>(target.Lock());
        for (int i = 0; i < height * target.Stride() / 2; ++i) color[i] = (i * 3571 + 8953) & 65535;
        target.Unlock();
        auto* alpha = static_cast<unsigned short*>(a.Get_Surface()->Lock());
        auto* depth = static_cast<unsigned short*>(z.Get_Surface()->Lock());
        for (int i = 0; i < width * height; ++i) {
            alpha[i] = i % 3 == 0 ? 0 : i % 7 == 0 ? 127 : (87 * i) & 255;
            depth[i] = i % 5 == 0 ? 0x7fb5 : 0xffff;
        }
        a.Get_Surface()->Unlock();
        z.Get_Surface()->Unlock();

        auto before = gpu::stats();
        RGBClass tint(193, 57, 255), other(7, 252, 33);
        float step = 0.033f, phase = 0.975f;
        for (int k = 0; k < 72; ++k) {
            Point2D p(4 + k * 7 % 110, 5 + k * 13 % 67);
            Point2D q(3 + k * 11 % 117, 2 + k * 29 % 73);
            if (k % 8 == 0) q.X = p.X;
            if (k % 8 == 1) q.Y = p.Y;
            if (k % 16 == 5) q = p;
            if (k % 16 == 6) { p = Point2D(63, 46); q = Point2D(5, 75); }
            // After the first pan the rising line crosses the physical end
            // of the alpha ring at (37,17), before changing rows.
            if (k % 16 == 7) { p = Point2D(26, 17); q = Point2D(89, 16); }
            int first = 19 - k, last = k % 3 == 0 ? -190 : k % 3 == 1 ? 243 : 24 - k;
            float intensity = k % 3 == 0 ? 1.0f : k % 3 == 1 ? 0.71f : 0.375f;
            auto& out = result.returns;
            out.push_back(target.Draw_Masked_Line(p, q, 0x534f, k & 1));
            out.push_back(target.Draw_Masked_Dashed_Line(p, q, 0x719f, dash, k & 15, !(k & 1)));
            if (k % 7 == 3) { p.X -= 33; q.Y += 35; }
            out.push_back(target.Draw_Ping_Pong_Gradient_Line(clip, p, q, tint, other, step, phase));
            result.phases.push_back(step);
            result.phases.push_back(phase);
            out.push_back(target.Draw_Depth_Glow_Line(clip, p, q, 307, first, last, k & 1));
            out.push_back(target.DrawRGBMultiplyingLine(clip, p, q, tint, intensity, last, first));
            out.push_back(target.Draw_Trail_Line(clip, p, q, other, 191, first - 7, last - 7));
            out.push_back(target.Draw_Depth_Shaded_Line(clip, p, q, 0xf32e, last - 3, first - 3, k & 2));
            out.push_back(target.Draw_Depth_Antialiased_Line(clip, p, q, tint, first - 12, last - 12,
                                                              k & 8, k & 1, k & 2, k & 4, intensity));
            if (gpu::verifying() && gpu::stats().mismatches[family]) {
                std::fprintf(stderr, "Pass %d, case %d: (%d,%d) to (%d,%d)\n", pass, k, p.X, p.Y, q.X, q.Y);
                CHECK(false);
            }
        }
        auto after = gpu::stats();
        if (gpu::active()) {
            CHECK(after.calls[family] - before.calls[family] >= 500);
            if (!gpu::verifying()) CHECK(after.submits == before.submits);
        }
        result.capture(target);
        result.capture(*a.Get_Surface());
        result.capture(*z.Get_Surface());
    }
    AlphaBuffer = nullptr;
    DepthBuffer = nullptr;
    return result;
}
} // namespace

int main()
{
    const auto reference = render();
    CHECK(gpu::start());
    gpu::set_verify(true);
    CHECK(render() == reference);
    auto checked = gpu::stats();
    CHECK(checked.comparisons[family] >= 1500);
    gpu::set_verify(false);
    CHECK(render() == reference);
    gpu::sync();
    auto done = gpu::stats();
    CHECK(!done.errors && !done.fallbacks[family] && !done.mismatches[family]);
    std::printf("Metal effect lines: %llu checks, %zu color/A/Z samples, "
                "%llu batched dispatches, %llu submissions. Pixels, return values and phases match\n",
                checked.comparisons[family], reference.samples.size(), done.calls[family] - checked.calls[family],
                done.submits - checked.submits);
    gpu::stop();
}
