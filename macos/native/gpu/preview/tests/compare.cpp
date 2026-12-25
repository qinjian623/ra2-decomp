// SPDX-License-Identifier: GPL-3.0-or-later
// Round-trip the engine's preview formats using generated images and a private test map.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>
#include "always.h"
#include "_surface.h"
#include "bsurface.h"
#include "ccini.h"
#include "ccfile.h"
#include "pcx.h"
#include "dsurface.h"
#include "game_directory.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "cell.h"
#include "isotype.h"
#include "overtype.h"
#include "preview.h"
#include "rules.h"
#include "tactical.h"
#include "scenario.h"
#include "xpipe.h"
#include "preview/preview_gpu.h"

namespace {
namespace gpu = ra2::gpu;
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
constexpr unsigned family = unsigned(gpu::Family::radar);

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "Preview test line %d: %s\n", __LINE__, #condition); \
    gpu::report(); std::abort(); } } while (false)

struct RGB565 : DSurface {
    static void configure() {
        HalfbrightMask = 0x7bef;
        QuarterbrightMask = 0x39e7;
        RedLeft = 3; RedRight = 11;
        GreenLeft = 2; GreenRight = 5;
        BlueLeft = 3; BlueRight = 0;
    }
};

Bytes capture(Surface& surface)
{
    int width = surface.Get_Width(), height = surface.Get_Height();
    Bytes bytes(width * height * 2);
    auto* first = static_cast<unsigned char*>(surface.Lock());
    CHECK(first && surface.Bytes_Per_Pixel() == 2);
    for (int y = 0; y < height; ++y)
        std::memcpy(bytes.data() + y * width * 2, first + y * surface.Stride(), width * 2);
    surface.Unlock();
    return bytes;
}

Bytes packet(int width, int height, int colors)
{
    Bytes bytes(12 + 2 * colors + width * height);
    const int header[] = {width, height, colors};
    std::memcpy(bytes.data(), header, sizeof(header));
    for (int i = 0; i < colors; ++i) {
        unsigned short key = (i * 2503 + 10) & 4095;
        std::memcpy(bytes.data() + 12 + 2 * i, &key, 2);
    }
    for (int i = 0; i < width * height; ++i)
        bytes[12 + 2 * colors + i] = (i * 31 + (i >> 3)) % colors;
    return bytes;
}

void select_map(CCINIClass& ini, const Bytes& expected)
{
    Bytes text(1024 * 1024);
    BufferPipe buf(text.data(), int(text.size()));
    int size = ini.Save(buf, false);
    CHECK(size > 0 && size < int(text.size()));
    auto* file = std::fopen("select.map", "wb");
    CHECK(file && std::fwrite(text.data(), 1, size, file) == std::size_t(size));
    std::fputs("\r\n[Map]\r\nSize=0,0,80,80\r\n[Header]\r\nNumberStartingPoints=1\r\nWaypoint1=11,21\r\n", file);
    CHECK(!std::fclose(file));
    MapPreviewClass selected;
    CHECK(selected.Read_INI_Preview("select.map"));
    CHECK(Scen->NumberStartingPoints == 1 && Scen->StartingPoints[0] == Point2D(11, 21));
    CHECK(capture(*selected.Get_Preview_Surface()) == expected);
    CHECK(!std::remove("select.map"));
}

void append(Bytes& results, const Bytes& block)
{
    results.insert(results.end(), block.begin(), block.end());
}

void pcx(Bytes& results, Surface& image, const Bytes& expected)
{
    // Exercise both the screenshot writer and the random map reader.
    CCFileClass file("encoded.pcx");
    CHECK(!Write_PCX_File(file, image, nullptr));
    auto* fp = std::fopen("encoded.pcx", "rb");
    CHECK(fp && !std::fseek(fp, 0, SEEK_END));
    long length = std::ftell(fp);
    CHECK(length > long(sizeof(PCX_HEADER)));
    std::rewind(fp);
    Bytes packed(length);
    CHECK(std::fread(packed.data(), 1, packed.size(), fp) == packed.size() && !std::fclose(fp));
    append(results, packed);
    MapPreviewClass loaded;
    CHECK(loaded.Read_PCX_Preview("encoded.pcx"));
    CHECK(capture(*loaded.Get_Preview_Surface()) == expected);
    CHECK(!std::remove("encoded.pcx"));
}

void padded_pcx(Bytes& results)
{
    // Odd-width planes can have a pad byte between adjacent channels.
    PCX_HEADER header{};
    header.id = 10;
    header.version = 5;
    header.encoding = 1;
    header.pixelsize = 8;
    header.width = 62;
    header.height = 34;
    header.color_planes = 3;
    header.byte_per_line = 64;
    auto* fp = std::fopen("padded.pcx", "wb");
    CHECK(fp && std::fwrite(&header, sizeof(header), 1, fp) == 1);
    Bytes expected;
    for (int y = 0; y < 35; ++y) {
        unsigned char rgb[3];
        for (int c = 0; c < 3; ++c) {
            rgb[c] = y * 37 + c * 65;
            std::fputc(0xff, fp); // 63 equal values
            std::fputc(rgb[c], fp);
            std::fputc(42, fp); // padding
        }
        int pixel = DSurface::Build_Hicolor_Pixel(rgb[0], rgb[1], rgb[2]);
        for (int x = 0; x < 63; ++x) {
            expected.push_back(pixel & 255);
            expected.push_back(pixel >> 8);
        }
    }
    CHECK(!std::fclose(fp));
    MapPreviewClass loaded;
    CHECK(loaded.Read_PCX_Preview("padded.pcx"));
    auto image = capture(*loaded.Get_Preview_Surface());
    CHECK(image == expected);
    append(results, image);
    CHECK(!std::remove("padded.pcx"));
}

void roundtrip(Bytes& results, int width, int height, int colors, bool full)
{
    auto bytes = packet(width, height, colors);
    MapPreviewClass preview;
    preview.Create_Preview_Surface(reinterpret_cast<char*>(bytes.data()));
    Surface& src = *preview.Get_Preview_Surface();
    append(results, capture(src));
    if (full) {
        auto* pixels = static_cast<unsigned short*>(src.Lock());
        CHECK(pixels);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                pixels[y * src.Stride() / 2 + x] = (y * 38467 + x * 23509) ^ (x * y);
        src.Unlock();
    }
    auto image = capture(src);
    pcx(results, src, image);
    CCINIClass ini;
    CHECK(preview.Write_INI(ini));
    Bytes packed(1024 * 1024);
    int length = ini.Get_UUBlock("PreviewPack", packed.data(), int(packed.size()));
    CHECK(length > 0 && length < int(packed.size()));
    packed.resize(length);
    append(results, packed);
    select_map(ini, image);
    MapPreviewClass restored;
    CHECK(restored.Read_INI(ini));
    CHECK(capture(*restored.Get_Preview_Surface()) == image);

    int size = 0;
    auto* block = reinterpret_cast<unsigned char*>(restored.Create_Paletted_Preview(64, size));
    CHECK(block && size == 12 + 128 + (width / 2) * (height / 2));
    results.insert(results.end(), block, block + size);
    MapPreviewClass thumbnail;
    thumbnail.Create_Preview_Surface(reinterpret_cast<char*>(block));
    append(results, capture(*thumbnail.Get_Preview_Surface()));
    delete[] block;

    // A valid compressed prefix is visible even if the dimensions are too large.
    ini.Put_Rect("Preview", "Size", Rect(0, 0, width, height + 1));
    CHECK(!restored.Read_INI(ini));
    image.resize(image.size() + 2 * width);
    CHECK(capture(*restored.Get_Preview_Surface()) == image);
}

void cells(Bytes& results)
{
    constexpr int w = 206, h = 55;
    DSurface surface(w, h, true);
    surface.Fill(0);
    gpu::preview::Grid grid(surface);
    CHECK(grid.active() == gpu::active());
    for (int i = 0; i < w * h; ++i) {
        int x = (i * 13) % (w / 2 + 3) * 2, y = (i * 53) % (h + 1);
        unsigned pair = i % 9 ? unsigned(i) * 127123423u : 0;
        unsigned short color = i * 4899;
        int level = (i % 5) * 25;
        bool ore = (i & 1) && level && level < 100;
        if (grid.active()) {
            grid.add(x, y, pair, color, level, ore);
        } else {
            if (ore) pair = DSurface::Blend_Pixel(color, pair, level);
            int left = DSurface::Blend_Pixel(color, pair >> 16, level);
            int right = DSurface::Blend_Pixel(color, pair, level);
            if (!left || !right) left = right = DSurface::Build_Hicolor_Pixel(128, 128, 128);
            surface.Put_Pixel_Clip(Point2D(x, y), left, surface.Get_Rect());
            surface.Put_Pixel_Clip(Point2D(x + 1, y), right, surface.Get_Rect());
        }
    }
    grid.draw();
    append(results, capture(surface));
}

void external_pixels()
{
    // A caller-supplied buffer cannot be a Metal destination.
    constexpr int w = 43, h = 11;
    unsigned short pixels[w * h]{};
    unsigned char indices[w * h];
    const unsigned short palette[] = {0x000, 0xfff, 0xf00, 0x00f};
    for (int i = 0; i < w * h; ++i) indices[i] = i % 4;
    BSurface surface(w, h, 2, pixels);
    const auto before = gpu::stats();
    CHECK(gpu::preview::read_indexed(surface, palette, 4, indices));
    CHECK(gpu::stats().fallbacks[family] == before.fallbacks[family] + 1);
    for (int i = 0; i < w * h; ++i) {
        const auto key = palette[indices[i]];
        CHECK(pixels[i] == DSurface::Build_Hicolor_Pixel((key >> 4) & 240, key & 240, (key & 15) << 4));
    }
}

Bytes render()
{
    BSurface scratch(800, 600, 2);
    AlternateSurface = &scratch;
    Bytes bytes;
    roundtrip(bytes, 161, 101, 64, true);
    roundtrip(bytes, 120, 94, 17, false);
    roundtrip(bytes, 19, 17, 1, false);
    padded_pcx(bytes);
    cells(bytes);
    MapPreviewClass generated;
    generated.Create_Preview();
    auto pixels = capture(*generated.Get_Preview_Surface());
    CHECK(!pixels.empty());
    append(bytes, pixels);
    AlternateSurface = nullptr;
    return bytes;
}
} // namespace

int main()
{
    auto cwd = fs::current_path();
    auto name = (fs::temp_directory_path() / "ra2-preview.XXXXXX").string();
    CHECK(mkdtemp(name.data()));
    fs::current_path(name);
    CHECK(ra2::platform::set_game_directory("."));
    ScenarioClass scenario;
    Scen = &scenario;
    CHECK(DirectDrawCreate(nullptr, &DirectDrawObject, nullptr) == DD_OK);
    WindowedMode = HicolorFlag = true;
    RGB565::configure();
    RulesClass rules;
    Rule = &rules;
    Tactical camera;
    IsometricTileTypeClass tile(ISOTILE_CLEAR, 0, 0, "Ground", false);
    // One generated TMP record with distinct left and right preview colors.
    struct {
        unsigned header[5] = {1, 1, 60, 30, 20};
        IsoTileRecord record{};
        unsigned char bytes[900]{};
    } tmp;
    tmp.record.LowColor.Red = 80;
    tmp.record.HighColor.Blue = 160;
    tile.ImageData = &tmp;
    tile.ImageAllocated = false;
    tile.Build_Preview_Tiles();
    OverlayTypeClass ore("Ore"), other("Other");
    ore.IsTiberium = true;
    ore.RadarColor = RGBClass(211, 180, 33);
    other.RadarColor = RGBClass(17, 180, 67);
    Map.MapClass::One_Time();
    Map.MapClass::Set_Map_Dimensions(Rect(0, 0, 24, 20), true, 0, false);
    Map.MapClass::Set_Local_Dimensions(Rect(2, 2, 20, 12));
    Scen->Set_Waypoint(0, Cell(20, 20));
    Map.Reset_Iterator();
    for (int i = 0; auto* cell = Map.Iterate(); ++i) {
        cell->ITType = ISOTILE_CLEAR;
        cell->SubTile = 0;
        cell->Height = i % 14;
        if (i % 3) {
            cell->Overlay = i % 2 ? ore.HeapID : other.HeapID;
            cell->OverlayData = (i / 2) % 8;
        }
    }
    const auto expected = render();
    CHECK(gpu::start());
    gpu::set_verify(true);
    CHECK(render() == expected);
    const auto checked = gpu::stats();
    CHECK(checked.comparisons[family] == 33 && !checked.mismatches[family]);
    gpu::set_verify(false);
    CHECK(render() == expected);
    gpu::sync();
    const auto done = gpu::stats();
    CHECK(!done.fallbacks[family] && !done.errors);
    CHECK(done.calls[family] - checked.calls[family] == 33);
    external_pixels();
    std::printf("Metal map previews: %llu checks, %zu bytes of image, PCX, PreviewPack and save data, "
                "%llu pixels in %llu dispatches. Map selection, short reads and CPU fallback match\n",
                checked.comparisons[family], expected.size(), done.pixels[family] - checked.pixels[family],
                done.calls[family] - checked.calls[family]);
    Map.Free_Cells();
    Map.Shutdown();
    Map.Array.Clear();
    tile.ImageData = nullptr;
    Rule = nullptr;
    gpu::stop();
    DirectDrawObject->Release();
    DirectDrawObject = nullptr;
    Scen = nullptr;
    fs::current_path(cwd);
    CHECK(fs::remove(name));
}
