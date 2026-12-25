// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the in-game panel helper, including its real Draw_Shape call.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
#include "always.h"
#include "_surface.h"
#include "bsurface.h"
#include "convert.h"
#include "dsurface.h"
#include "menu_backdrop.h"
#include "msanim.h"
#include "backdrop/backdrop.h"

namespace {
namespace gpu = ra2::gpu;
using Image = std::vector<unsigned short>;
constexpr unsigned surfaces = unsigned(gpu::Family::surface);
constexpr unsigned sprites = unsigned(gpu::Family::sprites);
constexpr unsigned short untouched = 0xf35a;

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Backdrop test line %d: %s\n", __LINE__, #condition); \
    gpu::report(); std::abort(); } } while (false)

struct Shape {
    SHPFile image{};
    unsigned char indices[1024 * 736];

    Shape(int width, int height) {
        image.Count = 1;
        auto& frame = image.Frames[0];
        image.Width = frame.Width = width;
        image.Height = frame.Height = height;
        frame.Offset = sizeof(image);
        CHECK(image.GetPixels(0) == indices);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                indices[y * width + x] = 1 + ((x * 31 + y * 137 + (x ^ y)) % 255);
    }
};

struct Drawer : ConvertClass {
    Drawer(PaletteClass& pal, Surface& surface) : ConvertClass(pal, pal, surface, 1, true) {
        auto* pixels = static_cast<unsigned short*>(IntensityTranslator);
        for (int i = 0; i < 256; ++i) pixels[i] = i * 337;
        Create_Blitters();
    }
};

Image capture(Surface& surface)
{
    auto* data = static_cast<unsigned short*>(surface.Lock());
    CHECK(data && surface.Bytes_Per_Pixel() == 2);
    Image image(data, data + surface.Get_Height() * surface.Stride() / 2);
    surface.Unlock();
    return image;
}

void panel(Surface& screen, Drawer& colors, Shape& art, Rect bounds, bool strip)
{
    auto before = gpu::stats();
    CHECK(ra2::game::fit_menu_panel(screen, colors, &art.image, screen.Get_Rect(), bounds, strip));
    if (!gpu::active()) return;
    auto after = gpu::stats();
    // The two surface operations are the temporary SHP buffer's clear
    // and the resampling pass. The sprite dispatch must stay between them.
    CHECK(after.calls[surfaces] - before.calls[surfaces] == 2);
    CHECK(after.calls[sprites] - before.calls[sprites] == 1);
    CHECK(after.pixels[surfaces] - before.pixels[surfaces] ==
          std::size_t(art.image.Width) * art.image.Height + std::size_t(bounds.Width) * bounds.Height);
    if (!gpu::verifying())
        CHECK(after.submits == before.submits && after.waits == before.waits);
}

Image render()
{
    DSurface format(32, 32, true);
    PaletteClass pal{};
    Drawer colors(pal, format);
    auto art = std::make_unique<Shape>(856, 736);
    auto bar = std::make_unique<Shape>(1024, 32);
    Image result;
    for (auto size : {Point2D(1366, 768), Point2D(1920, 1200)}) {
        BSurface screen(size.X, size.Y, 2);
        CHECK(screen.Fill(untouched));
        panel(screen, colors, *art, Rect(0, 0, size.X - 168, size.Y - 32), false);
        panel(screen, colors, *bar, Rect(0, size.Y - 32, size.X - 168, 32), true);
        auto image = capture(screen);
        CHECK(image[0] == 337 && image[1] != image[0]);
        CHECK(image[size.X - 1] == untouched && image.back() == untouched);
        CHECK(image[(size.Y - 32) * size.X] == 337);
        result.insert(result.end(), image.begin(), image.end());
    }

    // Vertical continuation, a non-zero origin and an odd, padded pitch.
    DSurface odd(817, 917, true);
    CHECK(odd.Fill(untouched));
    panel(odd, colors, *art, Rect(7, 13, 797, 893), false);
    CHECK(!ra2::game::fit_menu_panel(odd, colors, &bar->image, odd.Get_Rect(), Rect(0, 0, 810, 32), true));
    CHECK(!ra2::game::fit_menu_panel(odd, colors, &art->image, odd.Get_Rect(), Rect(9, 0, 816, 30), false));
    auto image = capture(odd);
    CHECK(image[0] == untouched && image[13 * odd.Stride() / 2 + 7] == 337);
    result.insert(result.end(), image.begin(), image.end());
    return result;
}

void fallback()
{
    DSurface format(32, 32, true);
    PaletteClass pal{};
    Drawer colors(pal, format);
    Shape shape(43, 31);
    Image memory(135 * 78, untouched);
    BSurface external(135, 78, 2, memory.data());
    auto before = gpu::stats();
    CHECK(ra2::game::fit_menu_panel(external, colors, &shape.image, external.Get_Rect(),
                                    external.Get_Rect(), false));
    CHECK(gpu::stats().fallbacks[surfaces] == before.fallbacks[surfaces] + 1);
    CHECK(memory[0] == 337 && memory[1] != memory[0]);
}
} // namespace

int main()
{
    WindowedMode = HicolorFlag = true;
    CHECK(DirectDrawCreate(nullptr, &DirectDrawObject, nullptr) == DD_OK);
    const auto reference = render();
    CHECK(gpu::start());
    gpu::set_verify(true);
    CHECK(render() == reference);
    const auto checked = gpu::stats();
    CHECK(checked.comparisons[surfaces] == 13 && checked.comparisons[sprites] == 5);
    CHECK(!checked.mismatches[surfaces] && !checked.mismatches[sprites]);
    gpu::set_verify(false);
    CHECK(render() == reference);
    const auto done = gpu::stats();
    CHECK(!done.errors && !done.fallbacks[surfaces] && !done.fallbacks[sprites]);
    fallback();
    std::printf("Metal backdrops: %zu pixels match in 1366x768 and 1920x1200 panels, "
                "bottom strips and a padded portrait surface. %llu submissions, CPU fallback OK\n",
                reference.size(), done.submits - checked.submits);
    gpu::stop();
    DirectDrawObject->Release();
    DirectDrawObject = nullptr;
}
