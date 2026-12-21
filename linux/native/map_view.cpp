// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_view.h"
#include "map_preview.h"
#include "game_archive.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "always.h"
#include "_surface.h"
#include "base64.h"
#include "ccini.h"
#include "dsurface.h"
#include "preview.h"
#include "rect.h"
#include "xstraw.h"

namespace {
using Bytes = std::vector<std::uint8_t>;

std::string_view trim(std::string_view text)
{
    auto start = text.find_first_not_of(" \t");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t") - start + 1);
}

// Only forward the checked preview sections to the legacy INI parser. Its
// Get_UUBlock uses a fixed-size line buffer, so rewrap without changing the
// original Base64 characters or the compressed blocks.
std::string pack_text(const Bytes &map)
{
    std::string_view text(reinterpret_cast<const char *>(map.data()), map.size());
    if (text.substr(0, 3) == "\xef\xbb\xbf") text.remove_prefix(3);
    std::string encoded;
    bool pack = false;
    while (!text.empty()) {
        auto end = text.find_first_of("\r\n");
        auto line = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        line = trim(line.substr(0, line.find(';')));
        if (line.empty()) continue;
        if (line.front() == '[') {
            pack = line.size() == 13 && !strncasecmp(line.data(), "[PreviewPack]", 13);
        } else if (pack) {
            encoded.append(trim(line.substr(line.find('=') + 1)));
        }
    }
    return encoded;
}

void load_ini(CCINIClass &ini, const Bytes &map, const ra2::MapPreview &checked, int capacity)
{
    auto encoded = pack_text(map);
    if (encoded.empty() || encoded.size() > std::size_t(capacity / 3 * 4))
        throw std::invalid_argument("PreviewPack exceeds the game's alternate surface");
    std::string text = "[Preview]\r\nSize=0,0," + std::to_string(checked.width) + "," +
                       std::to_string(checked.height) + "\r\n[PreviewPack]\r\n";
    for (std::size_t offset = 0, line = 1; offset < encoded.size(); offset += 120) {
        text += std::to_string(line++) + '=';
        text.append(encoded, offset, 120);
        text += "\r\n";
    }
    BufferStraw input(text.data(), static_cast<int>(text.size()));
    if (!ini.Load(input, false))
        throw std::runtime_error("CCINIClass::Load failed");

    // MapPreviewClass trusts both the parsed dimensions and LZO block sizes.
    // Require the engine to have decoded exactly the prevalidated bytes.
    auto rect = ini.Get_Rect("Preview", "Size", Rect(0, 0, 0, 0));
    Bytes expected(encoded.size() / 4 * 3), actual(expected.size());
    int len = Base64_Decode(encoded.data(), encoded.size(), expected.data(), expected.size());
    if (rect.Width != checked.width || rect.Height != checked.height || len <= 0 ||
        ini.Get_UUBlock("PreviewPack", actual.data(), actual.size()) != len ||
        std::memcmp(expected.data(), actual.data(), len) != 0)
        throw std::runtime_error("CCINIClass changed the validated preview data");
}

struct Video {
    ~Video()
    {
        PaletteSurface = nullptr;
        Reset_Video_Mode();
    }
};

struct Alternate {
    Surface *saved = AlternateSurface;
    explicit Alternate(Surface &scratch) { AlternateSurface = &scratch; }
    ~Alternate() { AlternateSurface = saved; }
};

bool matches(XSurface &image, const ra2::MapPreview &map)
{
    if (image.Get_Width() != map.width || image.Get_Height() != map.height ||
        image.Bytes_Per_Pixel() != 2)
        return false;
    auto *base = static_cast<const unsigned char *>(image.Lock());
    if (!base) return false;
    const auto *rgb = map.rgb.data();
    bool ok = true;
    for (int y = 0; y < map.height && ok; ++y) {
        auto row = reinterpret_cast<const unsigned short *>(base + y * image.Stride());
        for (int x = 0; x < map.width; ++x, rgb += 3) {
            if (row[x] != DSurface::Build_Hicolor_Pixel(rgb[0], rgb[1], rgb[2])) {
                ok = false;
                break;
            }
        }
    }
    return image.Unlock() && ok;
}
} // namespace

int ra2_native_map(const char *filename)
try {
    auto input = ra2::game::read_map(filename);
    const auto checked = ra2::read_map_preview(input);
    if (!MainWindow || DirectDrawObject)
        throw std::runtime_error("expected a window without an active display");
    Video video;
    Prep_Direct_Draw();
    DDSURFACEDESC display{};
    display.dwSize = sizeof(display);
    if (!DirectDrawObject || DirectDrawObject->GetDisplayMode(&display) != DD_OK)
        throw std::runtime_error("cannot query display");
    const int w = display.dwWidth, h = display.dwHeight;
    CCINIClass ini;
    load_ini(ini, input, checked, w * h * 2);
    if (!Set_Video_Mode(MainWindow, w, h, 16))
        throw std::runtime_error("cannot set video mode");
    std::unique_ptr<DSurface> screen(DSurface::Create_Primary());
    if (!screen || DSurface::PrimaryColorMode != COLORMODE_565)
        throw std::runtime_error("cannot create RGB565 primary surface");
    DSurface scratch(w, h, true);
    if (!scratch.Get_DD_Surface())
        throw std::runtime_error("cannot allocate map scratch space");
    Alternate restore(scratch);
    MapPreviewClass preview;
    if (!preview.Read_INI(ini) || !preview.Get_Preview_Surface())
        throw std::runtime_error("MapPreviewClass::Read_INI failed");
    XSurface &image = *preview.Get_Preview_Surface();
    if (!matches(image, checked))
        throw std::runtime_error("the game decoded different map pixels");
    const int width = std::max(1, std::min(w, h * checked.width / checked.height));
    const int height = std::max(1, std::min(h, w * checked.height / checked.width));
    Rect dest((w - width) / 2, (h - height) / 2, width, height);
    if (!screen->Fill(0) || !screen->Blit_From(dest, image, image.Get_Rect(), false, false))
        throw std::runtime_error("map display failed");
    Wait_Blit();
    std::printf("ra2: CCINIClass, MapPreviewClass %dx%d, DSurface RGB565 %dx%d\n",
                checked.width, checked.height, w, h);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "ra2: map: %s\n", error.what());
    return 1;
}
