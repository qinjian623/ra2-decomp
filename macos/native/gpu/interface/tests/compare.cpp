// SPDX-License-Identifier: GPL-3.0-or-later
// Compare the game's UI entry points on two offscreen DirectDraw surfaces.
#include "always.h"
#include "dsurface.h"
#include "srfcache.h"
#include "surface_ops.h"
#include <cstdio>
#include <cstring>
#include <vector>

extern bool GameInFocus;
extern LPDIRECTDRAW DirectDrawObject;
void ODInitMasks();
void __fastcall ODFillRectTrans(Rect*, Surface*, unsigned short, int);
void __fastcall ODDrawBevelDarken(const Rect&, Surface&, int, int);
namespace OwnerDraw {
void __fastcall ODDrawGradientRect(const Rect&, Surface&, int, int);
}

namespace {
namespace gpu = ra2::gpu;
using Pixel = unsigned short;
constexpr int width = 93, height = 59;

bool icons()
{
    SurfaceCacheClass cache;
    constexpr int h = 13;
    for (int w : {24, 27}) {
        BITMAPFILEHEADER file{};
        BITMAPINFOHEADER header{};
        file.bfType = 0x4d42;
        file.bfOffBits = sizeof(file) + sizeof(header) + 256 * sizeof(RGBQUAD);
        int stride = (w + 3) & ~3;
        file.bfSize = file.bfOffBits + stride * h;
        header.biWidth = w;
        header.biHeight = h;
        header.biSize = sizeof(header);
        header.biPlanes = 1;
        header.biBitCount = 8;
        header.biClrUsed = w == 24 ? 0 : 256;
        std::vector<unsigned char> bmp(file.bfSize);
        std::memcpy(bmp.data(), &file, sizeof(file));
        std::memcpy(bmp.data() + sizeof(file), &header, sizeof(header));
        auto* palette = bmp.data() + sizeof(file) + sizeof(header);
        for (int i = 0; i < 256; ++i) {
            palette[4*i] = i * 11;
            palette[4*i+1] = i * 3;
            palette[4*i+2] = i;
        }
        auto* samples = bmp.data() + file.bfOffBits;
        for (int i = 0; i < h * stride; ++i) samples[i] = i * 193;
        for (int bpp : {1, 2}) {
            auto start = gpu::stats();
            if (!cache.CacheBMP("tiny.bmp", bmp.data(), int(bmp.size()), bpp)) return false;
            auto* surface = cache.GetSurface("tiny.bmp");
            if (!surface || surface->Bytes_Per_Pixel() != bpp) return false;
            auto* pixels = static_cast<unsigned char*>(surface->Lock());
            if (!pixels) return false;
            bool ok = true;
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                unsigned i = samples[(h-1-y)*stride + x];
                auto* to = pixels + y*surface->Stride() + x*bpp;
                if (bpp == 1) ok &= *to == i;
                else ok &= *reinterpret_cast<Pixel*>(to) == DSurface::Build_Hicolor_Pixel(i, (3*i)&255, (11*i)&255);
            }
            surface->Unlock();
            cache.Remove("tiny.bmp");
            auto end = gpu::stats();
            auto f = unsigned(gpu::Family::surface);
            if (!ok || end.fallbacks[f] != start.fallbacks[f] || end.calls[f] != start.calls[f] + 1) return false;
        }
    }
    return true;
}

bool seed(DSurface& s)
{
    auto* pixels = static_cast<Pixel*>(s.Lock());
    if (!pixels) return false;
    const int pitch = s.Stride() / 2;
    for (int i = 0; i < pitch * height; ++i)
        pixels[i] = Pixel(i * 1937u + 0xba6d);
    return s.Unlock();
}

bool equal(DSurface& cpu, DSurface& metal, const char* label)
{
    // Lock must wait for outstanding GPU writes. Include the stride padding
    // and the region outside the requested rectangle in the comparison.
    auto* expected = static_cast<Pixel*>(cpu.Lock());
    auto* actual = static_cast<Pixel*>(metal.Lock());
    bool ok = expected && actual && cpu.Stride() == metal.Stride();
    if (ok) {
        const int pitch = cpu.Stride() / 2;
        for (int i = 0; i < pitch * height; ++i) {
            if (actual[i] == expected[i]) continue;
            std::fprintf(stderr, "%s x=%d y=%d CPU=%04x Metal=%04x\n",
                         label, i % pitch, i / pitch, expected[i], actual[i]);
            ok = false;
            break;
        }
    }
    if (actual) metal.Unlock();
    if (expected) cpu.Unlock();
    return ok && gpu::active() && gpu::stats().errors == 0;
}

bool exercise(bool batch)
{
    DSurface cpu(width, height, true), metal(width, height, true);
    if (!seed(cpu) || !seed(metal)) return false;
    const auto start = gpu::stats();
    auto check = [&](const char* name, gpu::Family family, auto draw) {
        {
            gpu::Reference reference;
            if (!draw(cpu)) return false;
        }
        const unsigned f = unsigned(family);
        const auto before = gpu::stats();
        if (!draw(metal)) return false;
        const auto after = gpu::stats();
        if (after.calls[f] == before.calls[f] || after.fallbacks[f] != before.fallbacks[f]) {
            std::fprintf(stderr, "%s did not run fully on Metal\n", name);
            return false;
        }
        return batch || equal(cpu, metal, name);
    };
    using gpu::Family;
    struct Ellipse { int rx, ry; Rect clip; };
    for (const auto& e : {Ellipse{31, 17, cpu.Get_Rect()}, Ellipse{13, 23, Rect(38, 9, 29, 41)},
                          Ellipse{19, 5, Rect(27, 24, 19, 6)}, Ellipse{1, 1, cpu.Get_Rect()}}) {
        if (!check("Draw_Ellipse", Family::effects, [&](DSurface& s) {
            return s.Draw_Ellipse(Point2D(46, 29), e.rx, e.ry, e.clip, 0xaf30 + e.ry);
        })) return false;
    }
    for (unsigned opacity : {0u, 37u, 100u, 143u}) {
        const Rect rect = opacity < 50 ? Rect(-5, -2, 29, 17) : Rect(61, 36, 39, 33);
        if (!check("Fill_Rect_Trans", Family::surface, [&](DSurface& s) {
            return s.Fill_Rect_Trans(rect, RGBClass(249, 121, 39), opacity);
        })) return false;
    }
    // The owner-draw helpers require a rectangle already inside the surface.
    for (int alpha : {0, 1, 127, 254, 255}) {
        if (!check("ODFillRectTrans", Family::surface, [&](DSurface& s) {
            Rect rect(12, 20, 81, 39);
            ODFillRectTrans(&rect, &s, 0x963b, alpha);
            return true;
        })) return false;
    }
    for (int amount : {0, 0x58df, 0x10000}) {
        for (int rows : {3, 13}) {
            if (!check("ODDrawGradientRect", Family::surface, [&](DSurface& s) {
                OwnerDraw::ODDrawGradientRect(Rect(3, 7, 73, rows), s, 0xfe03, amount);
                return true;
            })) return false;
        }
    }
    for (int left : {1, 8}) {
        if (!check("ODDrawBevelDarken", Family::surface, [&](DSurface& s) {
            ODDrawBevelDarken(Rect(8, 12, 85, 47), s, left, 5);
            return true;
        })) return false;
    }
    if (!batch) return true;
    if (gpu::stats().submits != start.submits) {
        std::fprintf(stderr, "UI draws submitted before the final surface lock\n");
        return false;
    }
    return equal(cpu, metal, "UI batch") && gpu::stats().submits == start.submits + 1;
}
} // namespace

int main()
{
    GameInFocus = true;
    if (!ra2::gpu::start() || !ra2::gpu::active() ||
        DirectDrawCreate(nullptr, &DirectDrawObject, nullptr) != DD_OK ||
        DirectDrawObject->SetDisplayMode(800, 600, 16) != DD_OK) return 1;
    DSurface::RedLeft = DSurface::BlueLeft = 3;
    DSurface::GreenLeft = 2;
    DSurface::RedRight = 11;
    DSurface::GreenRight = 5;
    DSurface::BlueRight = 0;
    // Loading a campaign directly has not yet initialized the masks used by
    // ODFillRectTrans. Menu launches initialize them before the first load.
    bool ok = exercise(false) && exercise(true);
    ODInitMasks();
    ok = ok && exercise(false) && exercise(true) && icons();
    ra2::gpu::report();
    DirectDrawObject->Release();
    DirectDrawObject = nullptr;
    ra2::gpu::stop();
    if (!ok) return 1;
    std::puts("Metal interface: 21 draws before and after palette init, individual and batched, plus four indexed icons OK");
    return 0;
}
