// SPDX-License-Identifier: GPL-3.0-or-later
#include "../window/internal.h"
#include "always.h"
#include "windlg.h"
#include "goptions.h"
#include "globals.h"
#include "mixfile.h"
#include "menu_text.h"
#include "localization.h"
#include "ra2_wide.h"
#include "stringtable.h"
#include <cstdlib>

BOOL CALLBACK Main_Options_Dialog_Proc(HWND, UINT, WPARAM, LPARAM); // original options dialog

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "menu font check %d: %s (%s)\n", __LINE__, #condition, SDL_GetError()); \
    return false; \
} } while (0)

namespace {
struct Snapshot {
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> image{nullptr, SDL_DestroySurface};

    Snapshot()
    {
        auto& screen = ra2::window::desktop();
        auto renderer = screen.renderer;
        auto previous = SDL_GetRenderTarget(renderer);
        // Check individual bits before Wayland or X11 scales the window.
        std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> target(
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                              screen.width, screen.height), SDL_DestroyTexture);
        if (!target || !SDL_SetRenderTarget(renderer, target.get())) return;
        if (SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer)) {
            ra2::window::draw_controls();
            image.reset(SDL_RenderReadPixels(renderer, nullptr));
        }
        SDL_SetRenderTarget(renderer, previous);
    }

    unsigned pixel(HWND control, int x, int y) const
    {
        POINT p{x, y};
        Uint8 r, g, b;
        if (!image || !ClientToScreen(control, &p) || !ScreenToClient(MainWindow, &p)) return 0;
        if (!SDL_ReadSurfacePixel(image.get(), p.x, p.y, &r, &g, &b, nullptr)) return 0;
        return (r << 16) | (g << 8) | b;
    }

    std::vector<unsigned> button(HWND control) const
    {
        RECT area{};
        std::vector<unsigned> result;
        if (!GetClientRect(control, &area)) return result;
        for (int y = 0; y < area.bottom; ++y)
            for (int x = 0; x < area.right; ++x)
                result.push_back(pixel(control, x, y));
        return result;
    }
};

bool check_options(bool translated)
{
    Options.DetailLevel = 2;
    Options.Difficulty = 1;
    Options.ScrollRate = 2;
    auto options = CreateDialogParamA(ProgramInstance, MAKEINTRESOURCEA(213), MainWindow,
                                     DLGPROC(Main_Options_Dialog_Proc), 0);
    CHECK(options);
    int result = 0;
    SetWindowLongA(options, DWL_USER, LONG(&result));
    SendMessageA(options, 0x497, 0, 0);
    ShowWindow(options, SW_SHOW);
    auto label = [&](int id) {
        char value[64]{};
        GetDlgItemTextA(options, id, value, sizeof(value));
        return std::string(value);
    };
    auto details = GetDlgItem(options, 1323);
    auto difficulty = GetDlgItem(options, 1295);
    auto speed = GetDlgItem(options, 1322);
    CHECK(details && difficulty && speed);
    CHECK(label(1651) == (translated ? "中" : "High"));
    CHECK(label(1648) == (translated ? "中文" : "Normal"));
    CHECK(label(1650) == (translated ? "文" : "Fast"));
    SendMessageA(details, WM_KEYDOWN, VK_HOME, 0);
    CHECK(label(1651) == "Low");
    SendMessageA(details, WM_KEYDOWN, VK_END, 0);
    CHECK(label(1651) == (translated ? "中" : "High"));
    SendMessageA(difficulty, WM_KEYDOWN, VK_LEFT, 0);
    CHECK(label(1648) == "Easy");
    SendMessageA(difficulty, WM_KEYDOWN, VK_RIGHT, 0);
    CHECK(label(1648) == (translated ? "中文" : "Normal"));
    SendMessageA(difficulty, WM_KEYDOWN, VK_END, 0);
    CHECK(label(1648) == "Hard");
    RECT area{};
    CHECK(GetClientRect(speed, &area));
    SendMessageA(speed, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 4));
    CHECK(label(1650) == "Slowest");
    SendMessageA(speed, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(area.right / 2, 4));
    CHECK(label(1650) == "Medium");
    SendMessageA(speed, WM_LBUTTONUP, 0, MAKELPARAM(area.right - 1, 4));
    CHECK(label(1650) == (translated ? "中" : "Fastest"));
    SendMessageA(speed, WM_MOUSEWHEEL, MAKEWPARAM(0, -120), 0);
    CHECK(label(1650) == "Faster");
    SendMessageA(speed, WM_MOUSEWHEEL, MAKEWPARAM(0, -120), 0);
    CHECK(label(1650) == (translated ? "文" : "Fast"));
    CHECK(DestroyWindow(options));
    return true;
}

bool check_file_name()
{
    HWND page = CreateDialogParamA(ProgramInstance, MAKEINTRESOURCEA(297), MainWindow, nullptr, 0);
    CHECK(page);
    ShowWindow(page, SW_SHOW);
    auto list = GetDlgItem(page, 1860);
    CHECK(list && SendMessageA(list, LB_ADDSTRING, 0, LPARAM("中文.yrm")) == 0);
    int height = SendMessageA(list, LB_GETITEMHEIGHT, 0, 0);
    CHECK(height >= 9);
    Snapshot view;
    int y = (height - 8) / 2;
    CHECK(view.pixel(list, 9, y) == 0xe4edf2 && view.pixel(list, 8, y) == 0x0b151e);
    CHECK(view.pixel(list, 13, y + 2) == 0xe4edf2 && view.pixel(list, 14, y + 2) == 0x0b151e);
    CHECK(view.pixel(list, 19, y) == 0xe4edf2);
    int suffix = 0;
    for (int row = y; row < y + 8; ++row)
        for (int x = 25; x < 57; ++x)
            suffix += view.pixel(list, x, row) == 0xe4edf2;
    CHECK(suffix > 0);
    CHECK(DestroyWindow(page));
    return true;
}
} // namespace

bool check_menu_text()
{
    struct Cleanup {
        ~Cleanup() {
            if (MainWindow) DestroyWindow(MainWindow);
            ra2::window::shutdown();
            SDL_Quit();
        }
    } cleanup;
    ProgramInstance = GetModuleHandleA(nullptr);
    WNDCLASSA cls{};
    cls.lpfnWndProc = DefWindowProcA;
    cls.hInstance = ProgramInstance;
    cls.lpszClassName = "menu-font-test";
    CHECK(RegisterClassA(&cls));
    MainWindow = CreateWindowExA(0, cls.lpszClassName, "Font", WS_VISIBLE,
                                 0, 0, 800, 600, nullptr, nullptr, ProgramInstance, nullptr);
    CHECK(MainWindow);
    HWND main = CreateDialogParamA(ProgramInstance, MAKEINTRESOURCEA(226), MainWindow, nullptr, 0);
    CHECK(main);
    ShowWindow(main, SW_SHOW);
    auto exit = GetDlgItem(main, 1006), single = GetDlgItem(main, 1667);
    auto before = Snapshot();
    auto original = before.button(exit);
    const bool chinese = ra2::i18n::chinese();
    const char* requested = std::getenv("RA2_LANGUAGE");
    const bool forced = chinese && requested && std::string_view(requested) == "zh";
    std::vector<unsigned> exit_label, single_label;
    CHECK(exit && single && !original.empty());
    {
        ra2::game::MenuText empty;
        CHECK(!empty.loaded());
        exit_label = Snapshot().button(exit);
        single_label = Snapshot().button(single);
        CHECK((exit_label != original) == chinese);
        CHECK((single_label != before.button(single)) == chinese);
        if (chinese) {
            CHECK(SetWindowTextA(single, "Media"));
            const auto media = Snapshot().button(single);
            CHECK(media != single_label);
            CHECK(SetWindowTextA(single, "多媒体"));
            CHECK(Snapshot().button(single) == media);
            CHECK(SetWindowTextA(single, "GUI:SinglePlayer"));
        }
        CHECK(check_options(false));
        SetFocus(exit);
    }
    {
        // A translated string can also be displayed when only the system
        // glyphs are available. Keep existing Chinese captions from the CSF.
        MixFileClass language("Translation.mix", nullptr);
        ra2::game::MenuText captions;
        CHECK(language.Entry_Count() == 1 && !captions.loaded());
        auto caption = Snapshot().button(exit);
        CHECK((caption != exit_label) == chinese);
        if (chinese) {
            CHECK((Snapshot().button(single) == single_label) == forced);
            CHECK(SetWindowTextA(exit, "中A"));
            CHECK(Snapshot().button(exit) == caption);
            CHECK(SetWindowTextA(exit, "GUI:ExitGame"));
        }
        CHECK(check_options(chinese));
        SetFocus(exit);
    }
    for (int pass = 0; pass < 2; ++pass) {
        MixFileClass fonts("Fonts.mix", nullptr);
        CHECK(fonts.Entry_Count() == 1);
        {
            ra2::game::MenuText plain;
            CHECK(plain.loaded() && Snapshot().button(exit) == exit_label);
            CHECK(check_file_name());
            SetFocus(exit);
        }
        MixFileClass language("Translation.mix", nullptr);
        CHECK(language.Entry_Count() == 1);
        {
            ra2::game::MenuText translated;
            CHECK(translated.loaded());
            Snapshot localized;
            const auto play = localized.button(single);
            CHECK((play == single_label) == forced);
            CHECK(SetWindowTextA(single, forced ? "单人游戏" : "Play solo"));
            CHECK(Snapshot().button(single) == play);
            CHECK(SetWindowTextA(single, "GUI:SinglePlayer"));
            const auto* mission = StringTable::FindString("Name:TestMission");
            CHECK(mission && !wcscmp(mission, L"Original Mission"));
            CHECK(localized.button(exit) != exit_label);
            RECT area{};
            CHECK(GetClientRect(exit, &area));
            int x = (area.right - 16) / 2, y = (area.bottom - 8) / 2;
            CHECK(localized.pixel(exit, x + 4, y) == 0xe4edf2);
            CHECK(localized.pixel(exit, x + 3, y) == 0x233949);
            CHECK(localized.pixel(exit, x + 8, y + 2) == 0xe4edf2);
            CHECK(check_options(true));
            SetFocus(exit);
        }
        CHECK(Snapshot().button(exit) == original);
    }
    CHECK(DestroyWindow(main));
    std::puts("ra2: Chinese button, UTF-8 list, key, mouse and wheel slider updates, English fallback");
    return true;
}
