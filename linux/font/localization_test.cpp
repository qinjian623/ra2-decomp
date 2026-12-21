// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>
#include "../native/pixels.h"

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "localization check %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {
using namespace ra2::pixels;
using namespace ra2::i18n;
using View = std::string_view;

bool fits(const char* key, int size, int room)
{
    const int width = measure(translate(key), size);
    if (width > 0 && width <= room) return true;
    std::fprintf(stderr, "%s needs %d pixels, available %d\n", key, width, room);
    return false;
}

// Verify the clipping path against a buffer with nontrivial row pitch.
bool label(const char* key, int scale, int width, int x = 1, int y = 4)
{
    constexpr int height = 50;
    std::vector<Color> pixels((width+2)*height + 2, 0);
    Canvas c{pixels.data()+1, width+2, width, height};
    if (chinese()) {
        if (!draw_label(c, x, y, key, paper, scale)) return false;
    } else c.label(x, y, key, paper, scale);
    if (pixels.front() || pixels.back()) return false;
    for (int row = 0; row < height; ++row)
        if (pixels[1+row*c.pitch+width] || pixels[2+row*c.pitch+width]) return false;
    return std::count_if(pixels.begin(), pixels.end(), [](auto p) { return p != 0; }) > 5;
}
} // namespace

int main(int argc, char** argv)
{
    CHECK(argc == 2);
    const bool chinese_enabled = !std::strcmp(argv[1], "zh");
    CHECK(chinese() == chinese_enabled);
    CHECK(View(translate("Custom room")) == "Custom room");
    CHECK(View(translate("my-map.yrm")) == "my-map.yrm");
    CHECK(measure("Esc") < 0);
    CHECK(measure_control("Esc") < 0);
    CHECK(measure_control("\xFF") < 0);
#ifdef RA2_MENU_CHINESE
    CHECK(measure_control("霜桥突围") == 56);
    std::array<Color, 18*16> pixels{};
    Canvas caption{pixels.data(),18,17,16};
    CHECK(draw_name(caption, 1, 1, 14, "霜桥.vxl", paper));
    CHECK(std::count_if(pixels.begin(), pixels.end(), [](auto c){ return c != 0; }) > 5);
    for (int i = 0; i < int(pixels.size()); ++i)
        if (i%18 < 1 || i%18 > 14 || i/18 < 1 || i/18 > 14) CHECK(!pixels[i]);
    CHECK(measure_control("中📁文") == measure_control("中?文"));
#else
    CHECK(measure_control("霜桥突围") < 0);
#endif
    CHECK(measure("\xFF") < 0);
    if (!chinese_enabled) {
        CHECK(View(translate("Media")) == "Media");
        CHECK(!draw_label({}, 0, 0, "SINGLE PLAYER", paper, 2));
        CHECK(label("NATIVE MENU", 6, 445));
        std::puts("labels: English fallback, no optional glyphs required");
        return 0;
    }
    CHECK(std::strstr(font_license(), "SIL OPEN FONT LICENSE"));
    CHECK(View(translate("Media")) == "多媒体");
    CHECK(View(translate("GUI:ExitGame")) == "退出游戏");
    CHECK(View(translate("F5 SAVE  /  F9 LOAD")) == "F5 保存 / F9 载入");
    CHECK(View(translate("Enter to preview   /   Esc to cancel")) == "按 Enter 试听    按 Esc 取消");
    CHECK(View(translate("RMB/A")) == "RMB/A");
    CHECK(status("FRAME -3") == "第 -3 帧");
    CHECK(status("FRAME 32.YRM").empty());
    CHECK(status("F5/F9 QUICK    953") == "F5/F9 快存档    第 953 帧");
    CHECK(status("HP 25 / 100    Area Guard") == "生命 25 / 100    区域警戒");
    CHECK(status("ROOM  Guard") == "房间  Guard");
    CHECK(status("Playing   /   Attack") == "正在试听  /  Attack");
    CHECK(status("16 SELECTED") == "已选中 16 个单位");
    CHECK(status("THIS WINDOW ONLY  /  LOADED  /  FRAME 991") == "仅限本窗口  /  已载入  /  第 991 帧");
    CHECK(status("PLACE BARRACKS NEAR YOUR BUILDINGS") == "在己方建筑附近放置兵营");
    CHECK(measure(status("LAYERS 4    FRAME 3/5    FACING 4/32    ZOOM 3X"), 16) > 0);
    constexpr struct { const char* key; const char* localized; } labels[] = {
#include "chinese.inc"
    };
    for (const auto& entry : labels) {
        CHECK(lookup(entry.key) == entry.localized);
        CHECK(measure(entry.localized) > 0);
        CHECK(label(entry.key, 1, 512));
    }
    constexpr struct { View format, localized; } messages[] = {
#include "status.inc"
    };
    auto sample = [](View format, bool localized) {
        std::string result;
        for (auto c : format) {
            if (c == '#') result += "23";
            else if (c == '@') result += "My room";
            else if (c == '*') result += localized ? "警戒" : "Guard";
            else result += c;
        }
        return result;
    };
    for (const auto& entry : messages) {
        auto source = sample(entry.format, false);
        CHECK(status(source) == sample(entry.localized, true));
        CHECK(label(source.c_str(), 1, 670));
    }
    CHECK(fits("NATIVE MENU", 42, 550));
    CHECK(fits("LAN DUEL", 22, 193));
    CHECK(fits("PRODUCTION", 22, 200));
    CHECK(fits("NEEDS BARRACKS", 12, 129));
    CHECK(fits("CLICK A TILE TO PLACE", 12, 129));
    CHECK(fits("F2 PRODUCTION", 12, 117));
    CHECK(fits("F5/F9 QUICK SAVE/LOAD", 12, 158));
    CHECK(fits("F6 SAVE DISK   F10 LOAD DISK", 12, 176));
    CHECK(fits("CTRL+1-6 SET GROUP    ALT+1-6 RECALL", 12, 330));
    CHECK(fits("DRAG SELECT   SHIFT ADD/REMOVE", 12, 210));
    const auto units = measure(status("I 99   V 99   H 99"), 16);
    CHECK(units > 0 && units <= 232);
    CHECK(fits("SAVE INCOMPATIBLE / CURRENT GAME KEPT", 12, 334));
    CHECK(fits("SPACE RESUME    R RESET    ESC BACK", 12, 232));
    CHECK(fits("ARROWS PAN  /  TAB SWITCHES UNIT  /  HOME FOLLOWS VEHICLE", 12, 378));
    CHECK(fits("Enter to preview   /   Esc to cancel", 14, 454));
    CHECK(fits("Next", 14, 48));
    CHECK(fits("GUI:KeyboardOptions", 14, 162));
    CHECK(fits("GUI:Briefing", 14, 162));
    CHECK(fits("GUI:Return", 14, 162));
    CHECK(fits("F1 BRIEFING", 12, 66));
    CHECK(fits("1-6 ORDER    P HOLD OR RESUME    C CANCEL    E REPAIR    X SELL    H MINE", 12, 464));
    CHECK(label("NATIVE MENU", 6, 260));
    CHECK(label("NATIVE MENU", 6, 21, -9, -11));
    CHECK(label("Press Esc 返回", 2, 120));
    std::puts("labels: Chinese dictionary, hotkeys, title sizes, RGB565 pitch and clipping");
}
