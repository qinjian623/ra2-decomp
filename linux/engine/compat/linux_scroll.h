// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

namespace ra2::game {
// Both RC dialogs change the same local preference. These choices match
// ScrollClass::Scroll_Coast, including its default continuous mode.
inline constexpr int scroll_method_id = 17321, edge_scroll_id = 17322;

inline bool add_scroll_method(HWND dialog, int x, int y, int width, int selected, bool edge)
{
    auto box = CreateWindowExA(0, "ComboBox", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                               CBS_DROPDOWNLIST | CBS_HASSTRINGS, x, y, width, 90, dialog,
                               HMENU(scroll_method_id), GetModuleHandleA(nullptr), nullptr);
    if (!box) return false;
    constexpr const char* choices[] = {"Right drag / Scroll", "Right drag / Fast", "Right drag / Invert"};
    for (auto choice : choices) {
        if (SendMessageA(box, CB_ADDSTRING, 0, LPARAM(choice)) < 0) {
            DestroyWindow(box);
            return false;
        }
    }
    SendMessageA(box, CB_SETITEMHEIGHT, WPARAM(-1), 23);
    SendMessageA(box, CB_SETITEMHEIGHT, 0, 20);
    if (SendMessageA(box, CB_SETCURSEL, selected, 0) != selected) return false;
    auto button = CreateWindowExA(0, "Button", "Edge scrolling",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                  x, y + 34, width, 20, dialog, HMENU(edge_scroll_id),
                                  GetModuleHandleA(nullptr), nullptr);
    if (!button) return false;
    SendMessageA(button, BM_SETCHECK, edge ? BST_CHECKED : BST_UNCHECKED, 0);
    return true;
}

inline bool edge_scroll(HWND dialog, bool previous)
{
    auto button = GetDlgItem(dialog, edge_scroll_id);
    return button ? SendMessageA(button, BM_GETCHECK, 0, 0) == BST_CHECKED : previous;
}

inline int scroll_method(HWND dialog, int previous)
{
    auto box = GetDlgItem(dialog, scroll_method_id);
    if (!box) return previous;
    const auto selected = SendMessageA(box, CB_GETCURSEL, 0, 0);
    return selected >= 0 && selected <= 2 ? int(selected) : previous;
}
} // namespace ra2::game
