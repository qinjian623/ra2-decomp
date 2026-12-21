// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "internal.h"
#include "../font/localization.h"
#include <commctrl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "keyboard.h"
#include "command.h"
#include "_command.h"
#include "index.h"

// Only the test programs use these helpers. Push events and let the
// original dialog loop dispatch them before the next timer callback.
namespace ra2::window::probe {
#define RA2_INPUT_CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "dialog input %d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); \
    std::abort(); } } while (false)

inline SDL_WindowID id() { return SDL_GetWindowID(desktop().sdl); }

inline void key(SDL_Scancode code, bool down, SDL_Keymod mods = 0)
{
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = id();
    event.key.down = down;
    event.key.mod = mods;
    event.key.scancode = code;
    RA2_INPUT_CHECK(SDL_PushEvent(&event));
}

inline void press(SDL_Scancode code, bool ctrl = false)
{
    const auto mods = ctrl ? SDL_KMOD_CTRL : 0;
    if (ctrl) key(SDL_SCANCODE_LCTRL, true, mods);
    key(code, true, mods);
    key(code, false, mods);
    if (ctrl) key(SDL_SCANCODE_LCTRL, false);
}

inline void push_text(const char* utf8)
{
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = id();
    text.text.text = utf8;
    RA2_INPUT_CHECK(SDL_PushEvent(&text));
}

inline void commit(const char* utf8)
{
    // Physical key and IME commit must not both insert a character.
    key(SDL_SCANCODE_P, true);
    push_text(utf8);
    key(SDL_SCANCODE_P, false);
}

inline std::string wide_title(HWND item)
{
    WCHAR text[256]{};
    SendMessageA(item, 0x4b3, 256, LPARAM(text));
    return utf8(LPARAM(text));
}

// Exercise the same save name on the template Edit and NewEditHandler.
// A supplementary character needs two UTF-16 units even though it is
// a single character to SDL.
inline void save_replacement(HWND h)
{
    std::string prefix;
    for (int i = 0; i < 77; ++i) prefix += "雪";
    auto field = find(h);
    // Save_Dialog_On_WM_COMMAND selects a slot using 0x4b2, not WM_SETTEXT.
    // Verify the owner's real length as well as the clipped readback.
    const std::string stem = prefix + "狼";
    WCHAR name[82]{};
    RA2_INPUT_CHECK(utf16(stem + "𠀀", LPARAM(name), 82) == 80);
    auto check_cut = [&] {
        RA2_INPUT_CHECK(SendMessageA(h, 0x4b3, 0, 0) == 78);
        RA2_INPUT_CHECK(wide_title(h) == stem && field->title == stem);
        SendMessageA(h, unicode_message, L'山', 0);
        RA2_INPUT_CHECK(wide_title(h) == stem + "山" && field->title == wide_title(h));
    };
    SendMessageA(h, 0x4b2, 0, LPARAM(name));
    check_cut();
    if (field->owner_edit && !field->native()) {
        SendMessageA(h, EM_SETLIMITTEXT, 0, 0);
        SendMessageA(h, 0x4b2, 0, LPARAM(name));
        RA2_INPUT_CHECK(wide_title(h) == stem + "𠀀");
        SendMessageA(h, EM_SETLIMITTEXT, 79, 0);
        check_cut();
        SendMessageA(h, EM_SETLIMITTEXT, 1, 0);
        SendMessageA(h, 0x4b2, 0, LPARAM(L"𠀀"));
        RA2_INPUT_CHECK(SendMessageA(h, 0x4b3, 0, 0) == 0 && field->title.empty());
        SendMessageA(h, EM_SETLIMITTEXT, 79, 0);
    }
    RA2_INPUT_CHECK(utf16(prefix + "𠀀", LPARAM(name), 82) == 79);
    SendMessageA(h, 0x4b2, 0, LPARAM(name));
    RA2_INPUT_CHECK(wide_title(h) == prefix + "𠀀" && field->title == wide_title(h));
    SendMessageA(h, 0x4b2, 0, 0);
    RA2_INPUT_CHECK(wide_title(h).empty() && field->title.empty());

    const std::string original = prefix + "狼山";
    RA2_INPUT_CHECK(SetWindowTextA(h, original.c_str()));
    const auto left = prefix.size(), right = left + std::strlen("狼");
    const auto scroll = field->offset;
    RA2_INPUT_CHECK(scroll >= 6 && scroll % 3 == 0);
    SendMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(4, 6));
    RA2_INPUT_CHECK(GetCapture() == h && field->anchor == scroll);
    for (size_t i = 1; i <= 2; ++i) {
        SendMessageA(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(-8, 6));
        RA2_INPUT_CHECK(field->offset == scroll - i * 3 && field->caret == field->offset);
    }
    SendMessageA(h, WM_LBUTTONUP, 0, MAKELPARAM(-8, 6));
    RA2_INPUT_CHECK(!GetCapture() && field->anchor == scroll && field->title == original);

    SendMessageA(h, EM_SETSEL, right, left);
    auto unchanged = [&] {
        RA2_INPUT_CHECK(wide_title(h) == original && field->title == original);
        RA2_INPUT_CHECK(field->anchor == right && field->caret == left);
    };
    SendMessageA(h, unicode_message, 0x1f4c1, 0);
    unchanged();
    auto ime = [&](const char* value) {
        push_text(value);
        MSG msg{};
        RA2_INPUT_CHECK(PeekMessageA(&msg, h, unicode_message, unicode_message, PM_NOREMOVE));
        while (PeekMessageA(&msg, h, unicode_message, unicode_message, PM_REMOVE))
            DispatchMessageA(&msg);
    };
    // A rejected supplementary character must not let a later character
    // in the same commit overwrite the selection.
    ime("𠀀林");
    unchanged();
    const bool clipboard = !std::strcmp(driver(), "dummy");
    if (clipboard) {
        RA2_INPUT_CHECK(SDL_SetClipboardText("📁"));
        SendMessageA(h, WM_PASTE, 0, 0);
        unchanged();
    }
    ime("林");
    RA2_INPUT_CHECK(wide_title(h) == prefix + "林山" && field->title == wide_title(h));
    SendMessageA(h, EM_SETSEL, left, -1);
    ime("河𠀀岸");
    RA2_INPUT_CHECK(wide_title(h) == prefix + "河" && field->title == wide_title(h));
    if (clipboard) {
        RA2_INPUT_CHECK(SetWindowTextA(h, original.c_str()));
        SendMessageA(h, EM_SETSEL, left, -1);
        RA2_INPUT_CHECK(SDL_SetClipboardText("河📁岸"));
        SendMessageA(h, WM_PASTE, 0, 0);
        RA2_INPUT_CHECK(wide_title(h) == prefix + "河" && field->title == wide_title(h));
    }
}

// Sample our own off-screen render target. No desktop pixels are read.
inline std::vector<Uint32> pixels(HWND item, int x, int y, int width, int height)
{
    auto renderer = desktop().renderer;
    auto previous = SDL_GetRenderTarget(renderer);
    auto target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 800, 600);
    RA2_INPUT_CHECK(target && SDL_SetRenderTarget(renderer, target));
    RA2_INPUT_CHECK(SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) && SDL_RenderClear(renderer));
    draw_controls();
    POINT start{x, y};
    RA2_INPUT_CHECK(ClientToScreen(item, &start) && ScreenToClient(desktop().top, &start));
    SDL_Rect area{int(start.x), int(start.y), width, height};
    auto image = SDL_RenderReadPixels(renderer, &area);
    RA2_INPUT_CHECK(image && image->w == width && image->h == height);
    std::vector<Uint32> result;
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            Uint8 r, g, b;
            RA2_INPUT_CHECK(SDL_ReadSurfacePixel(image, column, row, &r, &g, &b, nullptr));
            result.push_back((r << 16) | (g << 8) | b);
        }
    }
    SDL_DestroySurface(image);
    RA2_INPUT_CHECK(SDL_SetRenderTarget(renderer, previous));
    SDL_DestroyTexture(target);
    return result;
}

struct MissionInput {
    int edit_stage = 0, key_stage = 0;

    bool edit(HWND h)
    {
        if (edit_stage == 8) {
            RA2_INPUT_CHECK(GetFocus() == GetDlgItem(GetParent(h), 1319));
            RA2_INPUT_CHECK(!SDL_TextInputActive(desktop().sdl) && wide_title(h) == "夏");
            key(SDL_SCANCODE_LSHIFT, true, SDL_KMOD_SHIFT);
            press(SDL_SCANCODE_TAB);
            key(SDL_SCANCODE_LSHIFT, false);
            ++edit_stage;
            return false;
        }
        auto field = find(h);
        RA2_INPUT_CHECK(field && GetFocus() == h && SDL_TextInputActive(desktop().sdl));
        RA2_INPUT_CHECK(field->title == wide_title(h));
        char narrow[320]{};
        const int bytes = field->title.size();
        RA2_INPUT_CHECK(GetWindowTextLengthA(h) == bytes);
        RA2_INPUT_CHECK(GetWindowTextA(h, narrow, sizeof(narrow)) == bytes && narrow == field->title);
        switch (edit_stage++) {
        case 0:
            press(SDL_SCANCODE_A, true);
            commit("中📁文");
            press(SDL_SCANCODE_LEFT);
            press(SDL_SCANCODE_BACKSPACE);
            return false;
        case 1: {
            RA2_INPUT_CHECK(field->title == "中文");
#ifdef RA2_MENU_CHINESE
            RA2_INPUT_CHECK(pixels(h, 4, 4, 14, 14) != pixels(h, 18, 4, 14, 14));
#endif
            // The four-slot buffer can store the two BMP characters and
            // the terminator but only half the final surrogate pair.
            WCHAR clipped[4]{};
            RA2_INPUT_CHECK(SetWindowTextA(h, "中文📁") && wide_title(h) == "中文📁");
            RA2_INPUT_CHECK(SendMessageA(h, 0x4b3, 0, 0) == 4);
            RA2_INPUT_CHECK(SendMessageA(h, 0x4b3, 4, LPARAM(clipped)) == 2 && !clipped[2]);
            save_replacement(h);
            RA2_INPUT_CHECK(SetWindowTextA(h, "中文"));
            RA2_INPUT_CHECK(SendMessageA(h, EM_SETREADONLY, TRUE, 0) && !SDL_TextInputActive(desktop().sdl));
            SendMessageA(h, unicode_message, 'A', 0);
            RA2_INPUT_CHECK(field->title == "中文");
            RA2_INPUT_CHECK(SendMessageA(h, EM_SETREADONLY, FALSE, 0));
            press(SDL_SCANCODE_A, true);
            // A real clipboard is never used by the tests.
            if (!std::strcmp(driver(), "dummy")) {
                RA2_INPUT_CHECK(SDL_SetClipboardText("雾港伏击\r\nother line"));
                press(SDL_SCANCODE_V, true);
            } else commit("雾港伏击");
            return false;
        }
        case 2:
            RA2_INPUT_CHECK(field->title == "雾港伏击");
            if (!std::strcmp(driver(), "dummy")) {
                press(SDL_SCANCODE_A, true);
                press(SDL_SCANCODE_X, true);
                press(SDL_SCANCODE_V, true);
                return false;
            }
            ++edit_stage;
            [[fallthrough]];
        case 3:
            RA2_INPUT_CHECK(field->title == "雾港伏击");
            press(SDL_SCANCODE_HOME);
            press(SDL_SCANCODE_DELETE);
            press(SDL_SCANCODE_END);
            press(SDL_SCANCODE_BACKSPACE);
            return false;
        case 4:
            RA2_INPUT_CHECK(field->title == "港伏");
            press(SDL_SCANCODE_A, true);
            press(SDL_SCANCODE_BACKSPACE);
            return false;
        case 5: {
            RA2_INPUT_CHECK(field->title.empty());
            SDL_Event editing{};
            editing.type = SDL_EVENT_TEXT_EDITING;
            editing.edit.windowID = id();
            editing.edit.text = "xia";
            RA2_INPUT_CHECK(SDL_PushEvent(&editing));
            press(SDL_SCANCODE_TAB);
            press(SDL_SCANCODE_RETURN);
            press(SDL_SCANCODE_ESCAPE);
            return false;
        }
        case 6:
            RA2_INPUT_CHECK(field->title.empty() && field->preedit == "xia");
            commit("夏");
            return false;
        case 7:
            RA2_INPUT_CHECK(field->title == "夏" && field->preedit.empty());
            press(SDL_SCANCODE_TAB);
            return false;
        case 9:
            RA2_INPUT_CHECK(field->title == "夏");
            press(SDL_SCANCODE_BACKSPACE);
            return false;
        default:
            RA2_INPUT_CHECK(field->title.empty());
            return true;
        }
    }

    void save_field(HWND edit)
    {
        RA2_INPUT_CHECK(wide_title(edit) == "霜桥突围");
        RA2_INPUT_CHECK(GetFocus() == edit);
        RA2_INPUT_CHECK(SendMessageA(edit, EM_GETSEL, 0, 0) == MAKELONG(0, 12));
#ifdef RA2_MENU_CHINESE
        RA2_INPUT_CHECK(pixels(edit, 4, 4, 14, 14) != pixels(edit, 18, 4, 14, 14));
#endif
    }

    void confirm_delete(HWND dialog, const std::string& description)
    {
        HWND label = GetDlgItem(dialog, 1456);
        auto text = wide_title(label);
        auto c = find(label);
        RA2_INPUT_CHECK(c && text.size() >= description.size());
        RA2_INPUT_CHECK(text.substr(text.size() - description.size()) == description);
        RA2_INPUT_CHECK(c->title == text);
#ifdef RA2_MENU_CHINESE
        RA2_INPUT_CHECK(pixels(label, 0, 36, 14, 14) != pixels(label, 14, 36, 14, 14));
        // The last glyph would end early if the literal & disappeared.
        const int end = i18n::measure_control(description);
        RA2_INPUT_CHECK(end > 5 && end + 5 < c->width());
        RA2_INPUT_CHECK(pixels(label, end - 5, 36, 5, 14) != pixels(label, end, 36, 5, 14));
        // The stock rectangle has room for only three lines of the file
        // description. The final character must remain visible.
        WCHAR saved[256]{}, full[83]{L'?', L'\n', L'\n'};
        SendMessageA(label, 0x4b3, 256, LPARAM(saved));
        std::fill_n(full + 3, 79, L'龚');
        SendMessageA(label, 0x4b2, 0, LPARAM(full));
        const int per_line = c->width() / 14;
        const int x = 14 * (78 % per_line), y = 36 + 17 * (78 / per_line);
        auto before = pixels(label, x, y, 14, 14);
        full[81] = L'谭';
        SendMessageA(label, 0x4b2, 0, LPARAM(full));
        RA2_INPUT_CHECK(pixels(label, x, y, 14, 14) != before);
        SendMessageA(label, 0x4b2, 0, LPARAM(saved));
        RA2_INPUT_CHECK(wide_title(label) == text);
#endif
    }

    void load_list(HWND list, const std::string& description = "霜桥突围")
    {
        auto c = find(list);
        const int row = SendMessageA(list, LB_GETCURSEL, 0, 0);
        RA2_INPUT_CHECK(c && c->has_item(row));
        RA2_INPUT_CHECK(c->items[row].display() == description);
        RA2_INPUT_CHECK(c->items[row].columns.count(255) && c->items[row].columns.count(315));
#ifdef RA2_MENU_CHINESE
        const int y = (row - c->top_index) * c->row_height + 1;
        RA2_INPUT_CHECK(y >= 0 && y + 12 <= c->height());
        RA2_INPUT_CHECK(pixels(list, 5, y, 14, 12) != pixels(list, 19, y, 14, 12));
        const auto date = pixels(list, 238, y, 155, 12);
        RA2_INPUT_CHECK(std::any_of(date.begin(), date.end(), [&](auto color) {
            return color != date.front();
        }));
#endif
    }

    bool keyboard(HWND dialog)
    {
        HWND list = GetDlgItem(dialog, 1224), hotkey = GetDlgItem(dialog, 1229);
        RA2_INPUT_CHECK(list && hotkey);
        switch (key_stage++) {
        case 0:
            for (int i = 0; i < SendMessageA(list, LB_GETCOUNT, 0, 0); ++i) {
                auto cmd = reinterpret_cast<CommandClass*>(SendMessageA(list, LB_GETITEMDATA, i, 0));
                if (!cmd || std::strcmp(cmd->Get_Unique_Name(), "StopObject")) continue;
                SendMessageA(list, LB_SETCURSEL, i, 0);
                SendMessageA(dialog, WM_COMMAND, MAKEWPARAM(1224, LBN_SELCHANGE), LPARAM(list));
                RA2_INPUT_CHECK(GetFocus() == hotkey);
                press(SDL_SCANCODE_J, true);
                return false;
            }
            RA2_INPUT_CHECK(false);
            return false;
        case 1:
            RA2_INPUT_CHECK(SendMessageA(hotkey, HKM_GETHOTKEY, 0, 0) == MAKEWORD('J', HOTKEYF_CONTROL));
            press(SDL_SCANCODE_RETURN);
            return false;
        default:
            const int code = 'J' | WWKEY_CTRL_BIT;
            RA2_INPUT_CHECK(HotkeyCommands.Is_Present(code));
            RA2_INPUT_CHECK(!std::strcmp(HotkeyCommands[code]->Get_Unique_Name(), "StopObject"));
            press(SDL_SCANCODE_ESCAPE);
            return true;
        }
    }
};
#undef RA2_INPUT_CHECK
} // namespace ra2::window::probe
