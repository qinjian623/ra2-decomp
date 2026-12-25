// SPDX-License-Identifier: GPL-3.0-or-later
// Use the actual RadarClass background loop and the game's DirectDraw surface.
#include "always.h"
#include "radar/engine.h"
#include "mouse.h"
#include "bsurface.h"
#include "dsurface.h"
#include <cstdio>
#include <cstring>
#include <vector>

extern bool GameInFocus;

namespace {
namespace gpu = ra2::gpu;
namespace radar = ra2::gpu::radar;
constexpr unsigned family = unsigned(gpu::Family::radar);
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "Radar line %d: %s failed\n", __LINE__, #expr); return false; \
} } while (false)

class Probe : public MouseClass {
public:
    RGBClass* colors() { return BackgroundColors; }
    BSurface* image() { return BackgroundSurface; }
};

std::vector<unsigned short> read_surface(Surface& surface)
{
    int width = surface.Get_Width();
    std::vector<unsigned short> out(width*surface.Get_Height());
    auto* bytes = static_cast<unsigned char*>(surface.Lock());
    if (!bytes) return {};
    for (int y = 0; y < surface.Get_Height(); ++y)
        std::memcpy(out.data()+width*y, bytes+surface.Stride()*y, 2*width);
    surface.Unlock();
    return out;
}

bool clipped_restore(int w, int h, Rect box)
{
    BSurface source(w, h, 2);
    DSurface target(w, h, true);
    auto* data = static_cast<unsigned char*>(source.Lock());
    CHECK(data);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            reinterpret_cast<unsigned short*>(data + y * source.Stride())[x] = 1 + y*w + x;
    source.Unlock();
    const auto pixels = read_surface(source);
    CHECK(pixels.size() == unsigned(w*h));
    std::vector<unsigned short> expected(w*h, 0x5aaa);
    bool any = false;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (x >= box.X && y >= box.Y && x < box.X + box.Width && y < box.Y + box.Height) {
                expected[y*w+x] = pixels[y*w+x];
                any = true;
            }
    for (bool verify : {true, false}) {
        CHECK(target.Fill(0x5aaa));
        gpu::set_verify(verify);
        const auto before = gpu::stats();
        radar::restore(target, source, box.X, box.Y, box.Width, box.Height);
        CHECK(read_surface(target) == expected);
        gpu::set_verify(false);
        const auto after = gpu::stats();
        CHECK(after.calls[unsigned(gpu::Family::surface)] -
              before.calls[unsigned(gpu::Family::surface)] == unsigned(any));
        for (unsigned i = 0; i < unsigned(gpu::Family::count); ++i)
            CHECK(!after.fallbacks[i] && !after.mismatches[i]);
        CHECK(!after.errors);
    }
    return true;
}

bool scene(int cw, int ch)
{
    // MapClass relies on static zero-initialization for its map arrays.
    static Probe map;
    map.Clear_Radar();
    Rect cells(0, 0, cw, ch), all = cells;
    map.Compute_Background(cells, all, false);
    auto* ground = map.image();
    const int w = ground->Get_Width(), h = ground->Get_Height();
    CHECK(w && h && map.colors());
    DSurface target(w, h, true);
    CHECK(target.Bytes_Per_Pixel() == 2);
    std::vector<unsigned short> background, overlay;
    for (int pass = 0; pass < 2; ++pass) {
        gpu::set_verify(pass == 0);
        for (int i = 0; i < cw*ch; ++i)
            map.colors()[i] = RGBClass(i*97, 155+i*11, 24+i*73);
        const auto before = gpu::stats();
        map.Compute_Background(cells, all, false);
        {
            radar::Updates queue(true);
            for (int i = 0; i < 64; ++i) {
                // Redraw some of the same output pixels after a color change.
                int x = (7*i + 47) % (cw-1), y = (i*13 + 3) % ch;
                if (i & 1) { x = cw/2; y = ch/2; }
                Rect tile(x, y, 2, 1);
                map.colors()[x+y*cw] = RGBClass(250-i, 9*i, 64+i);
                map.colors()[x+1+y*cw] = RGBClass(i, i*3, 193);
                map.Compute_Background(cells, tile, false);
            }
        }
        radar::restore(target, *ground, 0, 0, w, h);
        {
            radar::Blips queue(&target, ground);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    unsigned color = (x+y*w)*151 & 65535;
                    CHECK(radar::plot(x, y, color));
                    switch ((x+y)%5) {
                    case 0: CHECK(radar::plot(x, y, radar::terrain)); break;
                    case 1: CHECK(radar::plot(x, y, radar::fog)); break;
                    case 2: CHECK(radar::plot(x, y, 0)); break;
                    case 3: CHECK(radar::plot(x, y, (~color) & 65535)); break;
                    }
                }
            }
        }
        auto after = gpu::stats();
        CHECK(after.errors == 0 && after.fallbacks[family] == 0 && after.mismatches[family] == 0);
        if (!pass) {
            CHECK(after.comparisons[family]-before.comparisons[family] == 66);
            background = read_surface(*ground);
            overlay = read_surface(target);
            CHECK(!background.empty() && !overlay.empty());
        } else {
            CHECK(after.calls[family]-before.calls[family] == 3);
            CHECK(after.submits == before.submits);
            CHECK(read_surface(*ground) == background);
            CHECK(read_surface(target) == overlay);
        }
    }
    return true;
}
} // namespace

int main()
{
    GameInFocus = true;
    if (!ra2::gpu::start() || !ra2::gpu::active() || DirectDrawCreate(nullptr, &DirectDrawObject, nullptr) != DD_OK ||
        DirectDrawObject->SetDisplayMode(800, 600, 16) != DD_OK) return 1;
    DSurface::RedLeft = DSurface::BlueLeft = 3;
    DSurface::GreenLeft = 2;
    DSurface::RedRight = 11;
    DSurface::GreenRight = 5;
    DSurface::BlueRight = 0;
    bool ok = scene(433, 302) && scene(162, 261) && scene(67, 83) && scene(140, 108) &&
              clipped_restore(116, 108, Rect(0, 4, 117, 105)) && // SOV03
              clipped_restore(101, 108, Rect(28, 0, 74, 96)) && // SOV07
              clipped_restore(101, 108, Rect(-4, -2, 81, 96)) &&
              clipped_restore(101, 108, Rect(100, 107, 8, 9)) &&
              clipped_restore(101, 108, Rect(101, 0, 7, 95)) &&
              clipped_restore(101, 108, Rect(0, 108, 81, 3));
    ra2::gpu::report();
    DirectDrawObject->Release();
    DirectDrawObject = nullptr;
    ra2::gpu::stop();
    if (!ok) return 1;
    std::puts("Metal radar: four map sizes, 256 overlapping updates, all blips and six clipped restores matched CPU");
    return 0;
}
