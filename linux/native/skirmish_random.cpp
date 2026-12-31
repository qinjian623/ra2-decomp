// SPDX-License-Identifier: GPL-3.0-or-later
#include "skirmish_random.h"
#include <SDL3/SDL.h>
#include <charconv>
#include <cstdio>
#include <cstring>
#include "always.h"
#include "window.h"
#include "../font/localization.h"
#include <commctrl.h>

bool __fastcall Skirmish_Has_Computer_After(int first);
namespace OwnerDraw {
HWND __fastcall Begin_Dialog(int, DLGPROC, int);
void __fastcall End_Dialog(HWND);
int __fastcall Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
bool Dialog_Message_Handler();
extern bool UseTemplateControls;
void Display_Dialog(HWND);
}

namespace ra2::trial {
namespace {
constexpr int terrain = 1029, players = 1003, size_box = 1030, ore = 1032, seed = 1019;
constexpr int back = 1472, generate = 1733, new_seed = 1569, title = 1684;

const char* label(const char* english, const char* chinese)
{
    return i18n::chinese() ? chinese : english;
}

// Use a separate file from Skirmish.txt. No player text, file names or
// commands are accepted by the generator. Keep a failed write invisible.
bool publish(int count, int number, int water, int size, int density)
{
    const char* temp = "SkirmishMap.tmp";
    auto* file = std::fopen(temp, "wb");
    if (!file) return false;
    const bool ok = std::fprintf(file, "%d %d %d %d %d\n", count, number, water, size, density) > 0;
    if (std::fclose(file) == 0 && ok && std::rename(temp, "SkirmishMap.txt") == 0) return true;
    std::remove(temp);
    return false;
}

struct Picker {
    HWND dialog = nullptr, count_text = nullptr, status = nullptr;
    int warned = 0;
    bool done = false, requested = false;

    int count() const { return SendDlgItemMessageA(dialog, players, TBM_GETPOS, 0, 0); }
    int choice(int id) const { return SendDlgItemMessageA(dialog, id, CB_GETCURSEL, 0, 0); }

    void count_changed()
    {
        char text[16];
        std::snprintf(text, sizeof(text), "%d / 8", count());
        SetWindowTextA(count_text, text);
        warned = 0;
        SetWindowTextA(status, "");
    }

    void randomize()
    {
        char text[8];
        std::snprintf(text, sizeof(text), "%d", SDL_rand(65536));
        SetDlgItemTextA(dialog, seed, text);
    }

    void accept()
    {
        const int seats = count(), water = choice(terrain), size = choice(size_box), density = choice(ore);
        if (seats < 2 || seats > 8 || water < 0 || water > 2 ||
            size < 0 || size > 3 || density < 0 || density > 100) return;
        char text[16]{};
        GetDlgItemTextA(dialog, seed, text, sizeof(text));
        unsigned number = 0;
        const auto* end = text + std::strlen(text);
        const auto parsed = std::from_chars(text, end, number);
        if (parsed.ec != std::errc{} || parsed.ptr != end || number > 65535) {
            SetWindowTextA(status, label("Enter a seed from 0 to 65535.", "请输入 0 到 65535 之间的种子。"));
            SetFocus(GetDlgItem(dialog, seed));
            SendDlgItemMessageA(dialog, seed, EM_SETSEL, 0, -1);
            return;
        }
        // The original picker asks before dropping a computer, even if there
        // are empty rows above that seat. Do not change the current roster.
        if (warned != seats && Skirmish_Has_Computer_After(seats)) {
            warned = seats;
            SetWindowTextA(status, label("Extra computers will be removed. Press Generate again.",
                                        "超出人数的电脑将移除。再次点击生成地图确认。"));
            SetFocus(GetDlgItem(dialog, generate));
            return;
        }
        if (!publish(seats, int(number), water, size, density)) {
            SetWindowTextA(status, label("Could not save the map settings.", "无法写入地图设置。"));
            return;
        }
        done = requested = true;
    }

    static INT_PTR CALLBACK process(HWND window, UINT msg, WPARAM w, LPARAM l)
    {
        auto* p = reinterpret_cast<Picker*>(GetWindowLongPtrA(window, DWL_USER));
        if (p && !p->done) {
            if (msg == WM_HSCROLL && HWND(l) == GetDlgItem(window, players)) {
                p->count_changed();
                return TRUE;
            }
            if (msg == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
                switch (LOWORD(w)) {
                case back: case IDCANCEL: p->done = true; return TRUE;
                case generate: case IDOK: p->accept(); return TRUE;
                case new_seed: p->randomize(); return TRUE;
                }
            }
        }
        return OwnerDraw::Default_Dialog_Proc(window, msg, w, l);
    }

    bool setup(int limit)
    {
        // Keep template 261's native controls. The original seed editor
        // assumes the full biome, time-of-day and preview artwork is present.
        const bool previous = OwnerDraw::UseTemplateControls;
        OwnerDraw::UseTemplateControls = true;
        dialog = OwnerDraw::Begin_Dialog(261, process, 0);
        OwnerDraw::UseTemplateControls = previous;
        if (!dialog) return false;
        // The SDL painter makes popup backgrounds opaque. Do not show the
        // previous map preview behind the controls for the new map.
        SetWindowLongA(dialog, GWL_STYLE, (GetWindowLongA(dialog, GWL_STYLE) & ~WS_CHILD) | WS_POPUP);
        for (HWND child = GetWindow(dialog, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            ShowWindow(child, SW_HIDE);

        auto field = [&](int id, int x, int y, int width, int height, const char* text = nullptr) {
            HWND child = GetDlgItem(dialog, id);
            if (!child) return false;
            LONG style = GetWindowLongA(child, GWL_STYLE);
            if (id != title) style |= WS_TABSTOP;
            // The RC terrain list requests alphabetical sorting. Its row
            // numbers must mean land, lake, islands in either language.
            if (id == terrain) style &= ~CBS_SORT;
            SetWindowLongA(child, GWL_STYLE, style);
            MoveWindow(child, x, y, width, height, FALSE);
            if (text) SetWindowTextA(child, text);
            EnableWindow(child, TRUE);
            ShowWindow(child, SW_SHOW);
            return true;
        };
        auto caption = [&](const char* text, int y, int x = 60, int width = 192) {
            return CreateWindowExA(0, "Static", text, WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                   x, y, width, 28, dialog, nullptr, nullptr, nullptr);
        };
        auto combo = [&](int id, int y, int rows) {
            SendDlgItemMessageA(dialog, id, CB_SETITEMHEIGHT, WPARAM(-1), 23);
            SendDlgItemMessageA(dialog, id, CB_SETITEMHEIGHT, 0, 22);
            return field(id, 254, y, 260, 27 + rows * 22);
        };
        if (!field(title, 40, 36, 720, 30, label("Random map", "随机地图")) ||
            !field(generate, 610, 110, 158, 36, label("Generate", "生成地图")) ||
            !field(back, 610, 513, 158, 36, label("Back", "返回")) ||
            !field(new_seed, 610, 340, 158, 36, label("New seed", "随机种子")) ||
            !combo(terrain, 114, 3) || !field(players, 254, 172, 195, 27) ||
            !combo(size_box, 230, 4) || !combo(ore, 288, 7) || !field(seed, 254, 344, 260, 27) ||
            !caption(label("Terrain", "地形"), 114) || !caption(label("Player slots", "玩家席位"), 172) ||
            !caption(label("Map size", "地图大小"), 230) || !caption(label("Ore density", "矿量"), 288) ||
            !caption(label("Seed (0-65535)", "种子 (0-65535)"), 344) ||
            !caption(label("Generate to preview the new map in the match setup.",
                           "生成后可在遭遇战设置中预览地图和起点。"), 430, 60, 680)) return false;
        count_text = caption("", 172, 466, 62);
        status = caption("", 516, 60, 535);
        if (!count_text || !status) return false;

        auto add = [&](int id, const char* value) {
            return SendDlgItemMessageA(dialog, id, CB_ADDSTRING, 0, LPARAM(value)) >= 0;
        };
        if (!add(terrain, label("Land", "陆地")) || !add(terrain, label("Lake", "湖泊")) ||
            !add(terrain, label("Islands", "群岛")) || !add(size_box, label("Small", "小")) ||
            !add(size_box, label("Medium", "中")) || !add(size_box, label("Large", "大")) ||
            !add(size_box, label("Huge", "超大"))) return false;
        for (int i = 0; i <= 100; ++i) {
            char item[8];
            std::snprintf(item, sizeof(item), "%d%%", i);
            if (!add(ore, item)) return false;
        }
        SendDlgItemMessageA(dialog, terrain, CB_SETCURSEL, 0, 0);
        SendDlgItemMessageA(dialog, size_box, CB_SETCURSEL, 0, 0);
        SendDlgItemMessageA(dialog, ore, CB_SETCURSEL, 40, 0);
        SendDlgItemMessageA(dialog, players, TBM_SETRANGE, TRUE, MAKELPARAM(2, 8));
        SendDlgItemMessageA(dialog, players, TBM_SETPOS, TRUE, limit >= 2 && limit <= 8 ? limit : 2);
        count_changed();
        SendDlgItemMessageA(dialog, seed, EM_LIMITTEXT, 9, 0);
        randomize();
        SetWindowLongPtrA(dialog, DWL_USER, LONG_PTR(this));
        OwnerDraw::Display_Dialog(dialog);
        SetFocus(GetDlgItem(dialog, terrain));
        return window::repaint();
    }
};
} // namespace

bool skirmish_random(int current_limit)
{
    Picker picker;
    if (picker.setup(current_limit))
        while (!picker.done && !OwnerDraw::Dialog_Message_Handler()) {}
    if (picker.dialog) OwnerDraw::End_Dialog(picker.dialog);
    return picker.requested;
}
} // namespace ra2::trial
