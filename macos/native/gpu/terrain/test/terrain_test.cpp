// SPDX-License-Identifier: GPL-3.0-or-later
// Run the staged engine methods on generated, in-memory TMP and SHP records.
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "always.h"
#include "_rect.h"
#include "_surface.h"
#include "_tactica.h"
#include "_rules.h"
#include "abuffer.h"
#include "alphashp.h"
#include "bsurface.h"
#include "dsurface.h"
#include "isotype.h"
#include "globals.h"
#include "geometry.h"
#include "cell.h"
#include "rules.h"
#include "scenario.h"
#include "tactical.h"
#include "palette.h"
#include "lightcon.h"
#include "msanim.h"
#include "zbuffer.h"
#include "terrain/terrain.h"

extern "C" {
extern bool CellShroudShapesLoaded;
extern SHPStruct const *CellShadowShapes;
extern SHPStruct const *CellFogShapes;
}

namespace {
namespace gpu = ra2::gpu;

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Terrain test line %d: %s\n", __LINE__, #condition); \
    gpu::report(); std::abort(); } } while (false)

constexpr unsigned family = unsigned(gpu::Family::terrain);
constexpr int w = 97, h = 71, top = 7;

struct RGB565 : DSurface {
    static void configure() {
        HalfbrightMask = 0x7bef;
        RedLeft = 3; RedRight = 11;
        GreenLeft = 2; GreenRight = 5;
        BlueLeft = 3; BlueRight = 0;
    }
};

struct Drawer : LightConvertClass {
    Drawer(PaletteClass& palette, Surface& surface, int levels)
        : LightConvertClass(palette, palette, surface, 1000, 1000, 1000, false, nullptr, levels)
    {
        for (int i = 0; i < levels * 256; ++i)
            static_cast<unsigned short*>(IntensityTranslator)[i] = (i * 5753) ^ (i >> 3);
    }
    void recolor() {
        // A palette used earlier in the same batch can change in place.
        for (int i = 0; i < IntensityLevels * 256; ++i)
            static_cast<unsigned short*>(IntensityTranslator)[i] ^= 0x3186;
    }
};

struct TerrainRecord {
    // Two subtiles, one empty. Start at an odd offset as in multi-record TMPs.
    unsigned header[6] = {2, 1, 60, 30, 0, 25};
    unsigned char padding{};
    IsoTileRecord record{};
    static constexpr int extra = 43 * 31;
    unsigned char bytes[1800 + 2 * extra]{};

    TerrainRecord() {
        static_assert(offsetof(TerrainRecord, record) == 25);
        record.IsHasExtraData = record.IsHasZData = 1;
        record.ZDataOffset = sizeof(record) + 900;
        record.ExtraOffset = sizeof(record) + 1800;
        record.ExtraZOffset = record.ExtraOffset + extra;
        record.ExtraX = 4;
        record.ExtraY = -23;
        record.ExtraWidth = 43;
        record.ExtraHeight = 31;
        record.RampType = 7;
        for (int i = 0; i < 900; ++i) {
            bytes[i] = i * 17;
            bytes[900 + i] = (i / 31) + (i * 7 % 21);
        }
        for (int i = 0; i < extra; ++i) {
            bytes[1800 + i] = i % 3 == 0 ? 0 : (i * 71) & 255;
            bytes[1800 + extra + i] = i % 50;
        }
    }
};

struct Shape {
    SHPFile image{};
    unsigned char indices[43 * 21]{};

    Shape() {
        image.Width = 54;
        image.Height = 24;
        image.Count = 1;
        auto& frame = image.Frames[0];
        frame.Left = 3;
        frame.Top = 2;
        frame.Width = 43;
        frame.Height = 21;
        frame.Offset = sizeof(SHPFile);
        for (unsigned i = 0; i < sizeof(indices); ++i) indices[i] = i;
    }
};

void masks()
{
    Shape shadow;
    CellShroudShapesLoaded = true;
    CellShadowShapes = CellFogShapes = &shadow.image;
    CellClass cell;
    cell.Draw_Shroud_Or_Fog_Shape(Point2D(-8, top - 5), TacticalRect, 0);
    cell.Draw_Shroud_Or_Fog_Shape(Point2D(42, top + 9), Rect(61, top + 12, 9, 11), 0);
    cell.Draw_Fog_Shape(Point2D(5, top - 2), TacticalRect, 0);
    cell.Draw_Fog_Shape(Point2D(42, top + 9), Rect(61, top + 12, 9, 11), 0);
    CellShadowShapes = CellFogShapes = nullptr;
    CellShroudShapesLoaded = false;

    AlphaShapeClass lamp;
    lamp.DrawRect = Rect(5, 1, shadow.image.Width, shadow.image.Height);
    lamp.ImageData = &shadow.image;
    AlphaShapeClass::Draw_All(TacticalRect);
    AlphaShapeClass::Draw_In_Area(Point2D(2, top), Rect(13, top + 3, 35, 20));
}

using Image = std::vector<unsigned short>;

void capture(Image& output, Surface& surface)
{
    auto* p = static_cast<unsigned short*>(surface.Lock());
    output.insert(output.end(), p, p + surface.Get_Height() * surface.Stride() / 2);
    surface.Unlock();
}

Image render()
{
    RulesClass rules;
    ScenarioClass scenario;
    Rule = &rules;
    Scen = &scenario;
    Tactical camera;
    camera.TacPixelX = camera.TacPixelY = 0;
    TacticalRect = Rect(0, top, w, h);
    ABuffer alpha(TacticalRect);
    ZBuffer depth(TacticalRect);
    AlphaBuffer = &alpha;
    DepthBuffer = &depth;
    BSurface target(w + 6, h + top + 3, 2);
    auto* dest = static_cast<unsigned short*>(target.Lock());
    for (int i = 0; i < target.Get_Width() * target.Get_Height(); ++i) dest[i] = 0x4110 + i;
    target.Unlock();
    PaletteClass palette;
    for (int i = 0; i < 256; ++i) palette[i] = RGBClass(i, 255 - i, i >> 1);
    Drawer bright(palette, target, 53), dark(palette, target, 27);
    TerrainRecord image;
    IsometricTileTypeClass tile(ISOTILE_CLEAR, 0, 0, "TestTerrain", true);
    tile.ImageData = &image;
    tile.ImageAllocated = false;
    Image result;
    for (int pass = 0; pass < 3; ++pass) {
        if (pass) {
            const int x = pass == 1 ? -10 : 38;
            const int y = pass == 1 ? -1 : -32;
            alpha.Pan(x, y, 127);
            depth.Pan(x, y, 65535);
        }
        masks();
        for (int n = 1; n <= 4; ++n) {
            alpha.Update(Rect(8 + n, 0, n, 4));
            depth.Update(Rect(9, 0, n, 3));
        }
        alpha.Update(Rect(0, 0, w, 1));
        depth.Update(Rect(0, 0, w, 1));
        depth.Fill(0x7fc0, Rect(9, 2, 23, 51));
        alpha.Fill(255, Rect(7, 12, 31, 37));
        const auto begin = gpu::stats();
        for (int i = 0; i < 128; ++i) {
            const int x = (i * 13 % (w + 44)) - 40;
            const int y = top + (i * 17 % (h + 30)) - 12;
            const int mode = i % 8;
            rules.IsBlendedFog = mode == 5;
            image.record.IsHasZData = mode != 6;
            image.record.IsHasExtraData = i % 3 != 0;
            const Rect clip = i % 4 == 1 ? Rect(7, top + 4, w - 12, h - 6) : TacticalRect;
            tile.Draw_Tile(i % 5 == 1 ? &dark : &bright, 1, target, x, y, clip, i % 6,
                           i * 37 - 85, mode != 7, 0, mode == 2, mode == 3,
                           mode == 4 || mode == 5, 0xbaea);
            if (i == 42) bright.recolor();
        }
        // Clip both edges at once, including runs shorter than a pair and
        // staggered starts for the checkerboard fog path.
        image.record.IsHasExtraData = 0;
        image.record.IsHasZData = 1;
        rules.IsBlendedFog = false;
        for (int left = 0; left < 60; ++left) {
            Rect thin(12 + left, top + 1 + left % 4, 1 + left % 3, 26);
            tile.Draw_Tile(&bright, 1, target, 12, top + 1, thin, 1, 1000, true, 0,
                           false, false, (left + pass) % 2, 0xad12);
        }
        image.record.IsHasExtraData = 1;
        // Only the raised extension intersects the visible rectangle.
        tile.Draw_Tile(&dark, 1, target, 23, top + h + 1, TacticalRect, 2, 255,
                       true, 0, false, false, false, 0);
        const auto end = gpu::stats();
        if (gpu::active()) {
            CHECK(end.calls[family] - begin.calls[family] > 90);
            if (!gpu::verifying()) CHECK(end.submits == begin.submits);
        }
        // Check the ring and image padding as well as the visible rectangle.
        capture(result, target);
        capture(result, *alpha.Get_Surface());
        capture(result, *depth.Get_Surface());
    }
    alpha.Copy_To(&target, Rect(1, 1, 37, 21));
    depth.Copy_To(&target, Rect(52, 10, 40, 30));
    capture(result, target);
    tile.ImageData = nullptr;
    AlphaBuffer = nullptr;
    DepthBuffer = nullptr;
    Rule = nullptr;
    Scen = nullptr;
    return result;
}

void test_fallback()
{
    // Borrowed CPU memory cannot be written through an MTLBuffer. The CPU
    // fallback must first finish both GPU clears and then draw all 900 pixels.
    TacticalRect = Rect(0, 0, w, h);
    ABuffer alpha(TacticalRect);
    ZBuffer depth(TacticalRect);
    AlphaBuffer = &alpha;
    DepthBuffer = &depth;
    std::array<unsigned short, w * h> pixels{};
    BSurface external(w, h, 2, pixels.data());
    PaletteClass palette{};
    Drawer drawer(palette, external, 53);
    TerrainRecord image;
    image.record.IsHasExtraData = 0;
    std::memset(image.bytes, 1, 900);
    IsometricTileTypeClass tile(ISOTILE_CLEAR, 0, 0, "External", true);
    tile.ImageData = &image;
    tile.ImageAllocated = false;
    const auto before = gpu::stats();
    tile.Draw_Tile(&drawer, 1, external, 0, 0, TacticalRect, 0, 1024, true, 0,
                   false, false, false, 0);
    CHECK(gpu::stats().fallbacks[family] == before.fallbacks[family] + 1);
    int marked = 0;
    for (auto pixel : pixels) marked += pixel != 0;
    CHECK(marked == 900);
    tile.ImageData = nullptr;
    AlphaBuffer = nullptr;
    DepthBuffer = nullptr;
}
} // namespace

int main()
{
    RGB565::configure();
    const auto expected = render();
    CHECK(gpu::start());
    gpu::set_verify(true);
    CHECK(render() == expected);
    const auto checked = gpu::stats();
    CHECK(checked.comparisons[family] > 300 && !checked.mismatches[family]);
    gpu::set_verify(false);
    CHECK(render() == expected);
    gpu::sync();
    const auto done = gpu::stats();
    CHECK(!done.fallbacks[family] && !done.errors);
    test_fallback();
    std::printf("Metal terrain: %llu comparisons, %zu color/alpha/depth samples, "
                "%llu batched dispatches, %llu submissions, no differences. External CPU fallback OK\n",
                checked.comparisons[family], expected.size(), done.calls[family] - checked.calls[family],
                done.submits - checked.submits);
    gpu::stop();
}
