// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "resource_ids.h"
#include <commctrl.h>
#include <cstdio>
#include <cstring>

using namespace ra2::window;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "dialog check %d: %s\n", __LINE__, #expr); return false; } } while (false)

namespace {
HINSTANCE instance;
HWND top;
struct Notification {
    HWND target;
    int id, code;
} last{};
int commands, deletes, scrolls, paints;
ULONG_PTR last_data;
POINT last_click{-1, -1};
WNDPROC original;

LRESULT CALLBACK intercept(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_LBUTTONDOWN) last_click = {SHORT(LOWORD(l)), SHORT(HIWORD(l))};
    return CallWindowProcA(original, h, msg, w, l);
}

// Like the original ListBoxCtrlProc, keep the current row and scroll
// position outside the standard control and handle clicks in the subclass.
LRESULT CALLBACK skinned_list(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    static int first = 0, selected = -1;
    switch (msg) {
    case LB_GETTOPINDEX: return first;
    case LB_SETTOPINDEX: first = int(w); return 0;
    case LB_GETCURSEL: return selected;
    case LB_SETCURSEL:
        selected = int(w);
        SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), LBN_SELCHANGE), LPARAM(h));
        return 0;
    case WM_LBUTTONDOWN:
        return SendMessageA(h, LB_SETCURSEL, first + HIWORD(l) / SendMessageA(h, LB_GETITEMHEIGHT, 0, 0), 0);
    }
    return CallWindowProcA(original, h, msg, w, l);
}

INT_PTR CALLBACK dialog(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_INITDIALOG) {
        SetWindowLongA(h, DWL_USER, l);
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        ++commands;
        last = {HWND(l), LOWORD(w), HIWORD(w)};
        return TRUE;
    }
    if (msg == WM_DELETEITEM) {
        ++deletes;
        last_data = reinterpret_cast<DELETEITEMSTRUCT*>(l)->itemData;
    }
    if (msg == WM_HSCROLL) ++scrolls;
    if (msg == WM_PAINT) ++paints;
    return FALSE;
}

void dispatch(HWND h = nullptr)
{
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (h && IsDialogMessageA(h, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

HWND open(int id)
{
    HWND h = CreateDialogParamA(instance, MAKEINTRESOURCEA(id), top, dialog, 123);
    if (h) ShowWindow(h, SW_SHOW);
    dispatch(h);
    return h;
}

bool key(Uint32 type, SDL_Scancode scancode, SDL_WindowID id = 0, SDL_Keycode symbol = SDLK_UNKNOWN,
         bool repeat = false)
{
    SDL_Event e{};
    e.type = type;
    e.key.scancode = scancode;
    e.key.key = symbol;
    e.key.repeat = repeat;
    e.key.down = type == SDL_EVENT_KEY_DOWN;
    e.key.windowID = id;
    return SDL_PushEvent(&e);
}

bool press(SDL_Scancode scancode)
{
    return key(SDL_EVENT_KEY_DOWN, scancode) && key(SDL_EVENT_KEY_UP, scancode);
}

bool mouse(Uint32 type, HWND h, int x, int y)
{
    POINT p{x,y};
    if (!ClientToScreen(h, &p) || !ScreenToClient(top, &p)) return false;
    float px, py;
    if (!to_window(p.x + 0.5f, p.y + 0.5f, &px, &py)) return false;
    SDL_Event e{};
    e.type = type;
    if (type == SDL_EVENT_MOUSE_MOTION) {
        e.motion.windowID = SDL_GetWindowID(desktop().sdl);
        e.motion.x = px;
        e.motion.y = py;
    } else {
        e.button.windowID = SDL_GetWindowID(desktop().sdl);
        e.button.x = px;
        e.button.y = py;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.clicks = 1;
    }
    return SDL_PushEvent(&e);
}

bool click(HWND h, int x = 5, int y = 5)
{
    return mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, h, x, y) && mouse(SDL_EVENT_MOUSE_BUTTON_UP, h, x, y);
}

bool render(HWND item, const char* snapshot = nullptr)
{
    auto r = desktop().renderer;
    CHECK(SDL_SetRenderDrawColor(r, 0, 0, 0, 255) && SDL_RenderClear(r));
    draw_controls();
    auto pixels = SDL_RenderReadPixels(r, nullptr);
    CHECK(pixels);
    if (snapshot) CHECK(SDL_SaveBMP(pixels, snapshot));
    auto sample = [&](int x, int y) {
        POINT p{x,y};
        Uint8 red = 0, green = 0, blue = 0;
        if (!ClientToScreen(item, &p) || !ScreenToClient(top, &p)) return 0;
        int px = int((p.x + 0.5f) * pixels->w / desktop().width);
        int py = int((p.y + 0.5f) * pixels->h / desktop().height);
        if (!SDL_ReadSurfacePixel(pixels, px, py, &red, &green, &blue, nullptr)) return 0;
        return (red << 16) | (green << 8) | blue;
    };
    auto border = sample(2, 4), face = sample(10, 4);
    SDL_DestroySurface(pixels);
    CHECK(border && face && border != face);
    return true;
}

bool menu(const char* snapshot)
{
    HWND h = open(IDD_MAIN_MENU);
    auto single = GetDlgItem(h, 1667), exit = GetDlgItem(h, IDC_EXIT_GAME);
    CHECK(h && single && exit && GetFocus() == exit);
    CHECK(GetWindowLongA(h, DWL_USER) == 123 && GetWindowLongA(h, DWL_DLGPROC) == LONG(dialog));
    CHECK(GetWindowLongA(h, GWL_STYLE) & WS_VISIBLE);
    CHECK(render(exit, snapshot));
    // Resize_Dialog measures a hidden popup with no parent while the main
    // display exists. It must not steal focus or replace DirectDraw.
    auto reference = CreateDialogParamA(instance, MAKEINTRESOURCEA(IDD_TEMPLATE), nullptr, nullptr, 0);
    RECT area{};
    CHECK(reference && !GetParent(reference) && !IsWindowVisible(reference));
    CHECK(GetClientRect(reference, &area) && area.right == 300 && area.bottom == 163);
    CHECK(DestroyWindow(reference) && desktop().top == top && GetFocus() == exit);
    CHECK(press(SDL_SCANCODE_TAB) && press(SDL_SCANCODE_RETURN));
    dispatch(h);
    CHECK(GetFocus() == single && last.target == single && last.id == 1667 && last.code == BN_CLICKED);
    CHECK(!EnableWindow(single, FALSE) && (GetWindowLongA(single, GWL_STYLE) & WS_DISABLED));
    int before = commands;
    CHECK(click(single));
    dispatch(h);
    CHECK(commands == before && EnableWindow(single, TRUE));
    auto options = GetDlgItem(h, IDC_OPTIONS);
    original = WNDPROC(SetWindowLongA(options, GWL_WNDPROC, LONG(intercept)));
    CHECK(original && mouse(SDL_EVENT_MOUSE_BUTTON_UP, options, 7, 13));
    dispatch(h);
    CHECK(commands == before);
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, options, 7, 13));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, options, -10, 11));
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_UP, exit, 3, 7));
    dispatch(h);
    CHECK(!GetCapture() && before == commands && last_click.x == 7 && last_click.y == 13);
    CHECK(click(options, 11, 5));
    dispatch(h);
    CHECK(commands == before + 1 && last.target == options && last_click.x == 11 && last_click.y == 5);
    CHECK(SetWindowLongA(options, GWL_WNDPROC, LONG(original)) == LONG(intercept));
    auto second = open(IDD_MAIN_MENU);
    CHECK(click(exit));
    dispatch(second);
    CHECK(last.target == GetDlgItem(second, IDC_EXIT_GAME));
    CHECK(SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE));
    CHECK(click(exit));
    dispatch(h);
    CHECK(last.target == exit && GetWindow(second, GW_HWNDPREV) == h);
    CHECK(DestroyWindow(second));
    CHECK(ShowWindow(h, SW_HIDE) && !IsWindowVisible(exit) && !(GetWindowLongA(h, GWL_STYLE) & WS_VISIBLE));
    CHECK(DestroyWindow(h) && !IsWindow(exit));
    return true;
}

bool options()
{
    HWND h = open(IDD_OPT_MAIN);
    HWND toggle = GetDlgItem(h, 1537), slider = GetDlgItem(h, 1322), combo = GetDlgItem(h, 1773);
    CHECK(h && toggle && slider && combo);
    CHECK(click(toggle));
    dispatch(h);
    CHECK(IsDlgButtonChecked(h, 1537) && last.target == toggle && last.code == BN_CLICKED);
    CHECK(press(SDL_SCANCODE_SPACE));
    dispatch(h);
    CHECK(!IsDlgButtonChecked(h, 1537));
    CHECK(SendMessageA(slider, TBM_GETRANGEMIN, 0, 0) == 0 &&
          SendMessageA(slider, TBM_GETRANGEMAX, 0, 0) == 100);
    SendMessageA(slider, TBM_SETRANGE, TRUE, MAKELPARAM(-2, 8));
    SendMessageA(slider, TBM_SETPOS, TRUE, 12);
    CHECK(SendMessageA(slider, TBM_GETPOS, 0, 0) == 8 && !scrolls);
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, slider, 6, 3));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, slider, 90, 3));
    CHECK(mouse(SDL_EVENT_MOUSE_BUTTON_UP, slider, 90, 3));
    dispatch(h);
    CHECK(scrolls >= 3 && !GetCapture() && SendMessageA(slider, TBM_GETPOS, 0, 0) == 3);
    CHECK(press(SDL_SCANCODE_HOME) && press(SDL_SCANCODE_RIGHT));
    dispatch(h);
    CHECK(SendMessageA(slider, TBM_GETPOS, 0, 0) == -1);
    RECT folded{}, expanded{};
    CHECK(GetWindowRect(combo, &folded));
    CHECK(SendMessageA(combo, CB_GETDROPPEDCONTROLRECT, 0, LPARAM(&expanded)) &&
          folded.top == expanded.top && folded.bottom < expanded.bottom);
    CHECK(SendMessageA(combo, 0x4c2, 0, LPARAM(L"800x600")) == 0);
    CHECK(SendMessageA(combo, CB_ADDSTRING, 0, LPARAM("1024x768")) == 1);
    CHECK(SendMessageA(combo, CB_SETITEMDATA, 1, 0x451) == 0);
    CHECK(SendMessageA(combo, CB_GETITEMDATA, 1, 0) == 0x451);
    CHECK(SendMessageA(combo, CB_GETITEMDATA, 2, 0) == CB_ERR);
    CHECK(SendMessageA(combo, CB_SETCURSEL, 0, 0) == 0);
    CHECK(click(combo));
    dispatch(h);
    CHECK(GetCapture() == combo && SendMessageA(combo, CB_GETDROPPEDSTATE, 0, 0));
    CHECK(press(SDL_SCANCODE_DOWN) && press(SDL_SCANCODE_ESCAPE));
    dispatch(h);
    CHECK(!GetCapture() && SendMessageA(combo, CB_GETCURSEL, 0, 0) == 0);
    int row = SendMessageA(combo, CB_GETITEMHEIGHT, 0, 0);
    CHECK(click(combo) && click(combo, 8, folded.bottom - folded.top + row + 2));
    dispatch(h);
    CHECK(!GetCapture() && SendMessageA(combo, CB_GETCURSEL, 0, 0) == 1);
    char value[32]{};
    CHECK(GetWindowTextA(combo, value, sizeof(value)) == 8 && !std::strcmp(value, "1024x768"));
    CHECK(SendMessageA(combo, CB_FINDSTRINGEXACT, -1, LPARAM("800X600")) == 0);
    CHECK(SendMessageA(combo, CB_DELETESTRING, 1, 0) == 1 && last_data == 0x451);
    CHECK(SendMessageA(combo, CB_GETCURSEL, 0, 0) == CB_ERR);
    // A combo at the bottom opens upward. Choose its last and first rows
    // through actual SDL button events, not CB_SETCURSEL.
    auto lower = CreateWindowExA(0, "ComboBox", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                 110, 532, 94, 146, h, HMENU(19761), nullptr, nullptr);
    CHECK(lower && GetWindowRect(lower, &folded));
    for (int i = 0; i < 7; ++i) CHECK(SendMessageA(lower, CB_ADDSTRING, 0, LPARAM("player")) == i);
    CHECK(click(lower));
    dispatch(h);
    CHECK(GetCapture() == lower && SendMessageA(lower, CB_GETDROPPEDCONTROLRECT, 0, LPARAM(&expanded)));
    CHECK(expanded.bottom == folded.bottom && expanded.top < folded.top);
    CHECK(click(lower, 8, -5));
    dispatch(h);
    CHECK(!GetCapture() && SendMessageA(lower, CB_GETCURSEL, 0, 0) == 6);
    CHECK(click(lower) && click(lower, 8, expanded.top - folded.top + 4));
    dispatch(h);
    CHECK(!GetCapture() && SendMessageA(lower, CB_GETCURSEL, 0, 0) == 0);
    CHECK(DestroyWindow(h) && deletes == 2);
    return true;
}

bool edit_composition(HWND parent, HWND edit)
{
    CHECK(GetFocus() == edit && SetWindowTextA(edit, "A旧B"));
    SendMessageA(edit, EM_SETSEL, 1, 4);
    auto field = find(edit);
    CHECK(field);
    auto preview = [&](const char* text, int start, int length) {
        SDL_Event e{};
        e.type = SDL_EVENT_TEXT_EDITING;
        e.edit.windowID = SDL_GetWindowID(desktop().sdl);
        e.edit.text = text;
        e.edit.start = start;
        e.edit.length = length;
        return SDL_PushEvent(&e);
    };
    auto cursor_at = [&](int column) {
        POINT origin{};
        float left, x, y;
        SDL_Rect area{};
        int cursor = -1;
        return ClientToScreen(edit, &origin) && ScreenToClient(top, &origin) &&
               to_window(origin.x, origin.y, &left, &y) &&
               to_window(origin.x + 4 + column, origin.y, &x, &y) &&
               SDL_GetTextInputArea(desktop().sdl, &area, &cursor) &&
               area.x == int(left) && cursor == int(x - left);
    };
    // A Chinese character precedes the active two-letter segment. Physical
    // navigation and deletion keys belong to the ongoing composition.
    CHECK(preview("桥pin", 1, 2) && press(SDL_SCANCODE_LEFT) && press(SDL_SCANCODE_BACKSPACE) &&
          press(SDL_SCANCODE_RIGHT) && press(SDL_SCANCODE_DELETE));
    dispatch(parent);
    CHECK(field->title == "A旧B" && SendMessageA(edit, EM_GETSEL, 0, 0) == MAKELONG(1, 4));
    CHECK(field->preedit_cursor == 3 && field->preedit_end == 5);
    auto view = edit_preview(*field);
    CHECK(view.line == "A桥pinB" && view.caret == edit_width(*field, view.line, 4) &&
          view.marked_end == edit_width(*field, view.line, 6) && cursor_at(view.caret));
    const int old = view.caret;
    CHECK(preview("桥pin", 2, 1));
    dispatch(parent);
    view = edit_preview(*field);
    CHECK(view.caret > old && view.caret == edit_width(*field, view.line, 5) && cursor_at(view.caret));
    draw_controls();

    // Scroll just the provisional line. A missing cursor defaults to the
    // end, and cancelling restores the original value and selection.
    const std::string long_line(200, 'x');
    CHECK(preview(long_line.c_str(), -1, -1));
    dispatch(parent);
    view = edit_preview(*field);
    CHECK(view.line.size() < long_line.size() && view.caret == view.marked_end &&
          view.caret > 0 && view.caret <= field->width() - 9 && cursor_at(view.caret));
    CHECK(preview("", -1, -1));
    dispatch(parent);
    CHECK(!composing(edit) && field->title == "A旧B" && field->offset == 0 &&
          SendMessageA(edit, EM_GETSEL, 0, 0) == MAKELONG(1, 4) &&
          cursor_at(edit_width(*field, field->title, 4)));
    CHECK(press(SDL_SCANCODE_BACKSPACE));
    dispatch(parent);
    CHECK(field->title == "AB");
    return true;
}

bool edit_commits(HWND parent, HWND edit)
{
    SDL_Event input{};
    input.type = SDL_EVENT_TEXT_INPUT;
    input.text.windowID = SDL_GetWindowID(desktop().sdl);
    // The five-byte limit has room for "x" but not for the preceding
    // character. Keep "y" from the separate event in the same SDL poll.
    CHECK(SetWindowTextA(edit, "新"));
    input.text.text = "车x";
    CHECK(SDL_PushEvent(&input));
    input.text.text = "y";
    CHECK(SDL_PushEvent(&input));
    dispatch(parent);
    auto field = find(edit);
    CHECK(field && field->title == "新y");

    // Peeking leaves the first character in place. Moving focus mid-commit
    // must not transfer the rest of the text into a different edit.
    SendMessageA(edit, EM_LIMITTEXT, 0, 0);
    CHECK(SetWindowTextA(edit, ""));
    auto other = CreateWindowExA(0, "Edit", "", WS_CHILD | WS_VISIBLE, 0, 0, 80, 20,
                                 parent, HMENU(30101), instance, nullptr);
    CHECK(other && GetFocus() == edit);
    input.text.text = "红蓝";
    CHECK(SDL_PushEvent(&input));
    MSG msg{};
    CHECK(PeekMessageA(&msg, edit, unicode_message, unicode_message, PM_NOREMOVE) && msg.wParam == L'红');
    CHECK(PeekMessageA(&msg, edit, unicode_message, unicode_message, PM_REMOVE) && msg.wParam == L'红');
    DispatchMessageA(&msg);
    SetFocus(other);
    input.text.text = "绿";
    CHECK(SDL_PushEvent(&input));
    dispatch(parent);
    CHECK(field->title == "红" && find(other)->title == "绿");
    SetFocus(edit);
    CHECK(DestroyWindow(other));

    std::string long_name;
    for (int i = 0; i < 79; ++i) long_name += "雪";
    CHECK(SetWindowTextA(edit, long_name.c_str()));
    const auto start = field->offset;
    CHECK(start && mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, edit, 12, 6));
    CHECK(mouse(SDL_EVENT_MOUSE_MOTION, edit, -8, 6) && mouse(SDL_EVENT_MOUSE_BUTTON_UP, edit, -8, 6));
    dispatch(parent);
    CHECK(!GetCapture() && field->caret < start && field->caret % 3 == 0 && field->anchor >= start);
    return true;
}

bool save()
{
    HWND h = open(IDD_MISSION_SAVE);
    auto list = GetDlgItem(h, IDC_MISSION_SAVE_LIST), edit = GetDlgItem(h, IDC_MISSION_SAVE_DESC);
    CHECK(h && list && edit);
    CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(L"任务")) == 0);
    CHECK(SendMessageA(list, 0x4c8, 0, LPARAM("Autosave")) == 1);
    CHECK(SendMessageA(list, LB_SETITEMDATA, 1, 0x182) == 0);
    CHECK(SendMessageA(list, LB_GETITEMDATA, 1, 0) == 0x182);
    CHECK(SendMessageA(list, LB_FINDSTRING, -1, LPARAM("Auto")) == 1);
    CHECK(SendMessageA(list, LB_GETCOUNT, 0, 0) == 2);
    WCHAR wide[32]{};
    CHECK(SendMessageA(list, 0x4b6, 0, LPARAM(wide)) == 2 && !std::memcmp(wide, L"任务", 6));
    CHECK(SendMessageA(list, LB_SETITEMHEIGHT, 0, 20) == 0);
    CHECK(click(list, 15, 26));
    dispatch(h);
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 1 && last.target == list && last.code == LBN_SELCHANGE);
    for (int i = 2; i < 40; ++i) CHECK(SendMessageA(list, LB_ADDSTRING, 0, LPARAM("Manual")) == i);
    CHECK(SendMessageA(list, LB_SETCURSEL, 30, 0) == 30);
    RECT row{};
    CHECK(SendMessageA(list, LB_GETTOPINDEX, 0, 0) > 0 &&
          !SendMessageA(list, LB_GETITEMRECT, 30, LPARAM(&row)) && row.top >= 0 && row.bottom <= 255);
    original = WNDPROC(SetWindowLongA(list, GWL_WNDPROC, LONG(skinned_list)));
    CHECK(original);
    SetFocus(list);
    const int before = commands;
    CHECK(press(SDL_SCANCODE_END) && press(SDL_SCANCODE_END));
    dispatch(h);
    const int first = SendMessageA(list, LB_GETTOPINDEX, 0, 0);
    CHECK(first > 3 && first == find(list)->top_index && SendMessageA(list, LB_GETCURSEL, 0, 0) == 39);
    CHECK(find(list)->selected == 39 && commands == before + 1);
    SendMessageA(list, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
    CHECK(SendMessageA(list, LB_GETTOPINDEX, 0, 0) == first - 3 && find(list)->top_index == first - 3);
    CHECK(commands == before + 1 && click(list, 12, 8));
    dispatch(h);
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == first - 3 && find(list)->selected == first - 3);
    CHECK(commands == before + 2 && SetWindowLongA(list, GWL_WNDPROC, LONG(original)) == LONG(skinned_list));
    CHECK(!SendMessageA(list, LB_RESETCONTENT, 0, 0));
    CHECK(SendMessageA(list, LB_GETCOUNT, 0, 0) == 0 && deletes == 42);
    CHECK(click(edit) && press(SDL_SCANCODE_A) && press(SDL_SCANCODE_B));
    dispatch(h);
    CHECK(GetFocus() == edit && last.code == EN_CHANGE);
    char value[32]{};
    CHECK(GetWindowTextA(edit, value, sizeof(value)) == 2 && !std::strcmp(value, "ab"));
    CHECK(press(SDL_SCANCODE_LEFT) && press(SDL_SCANCODE_BACKSPACE));
    dispatch(h);
    CHECK(GetWindowTextA(edit, value, sizeof(value)) == 1 && !std::strcmp(value, "b"));
    CHECK(SendMessageA(edit, 0x4b2, 0, LPARAM(L"任务📁")));
    CHECK(SendMessageA(edit, 0x4b3, 4, LPARAM(wide)) == 2 && !std::memcmp(wide, L"任务", 6));
    CHECK(press(SDL_SCANCODE_BACKSPACE));
    dispatch(h);
    CHECK(SendMessageA(edit, 0x4b3, 32, LPARAM(wide)) == 2 && !std::memcmp(wide, L"任务", 6));
    SendMessageA(edit, EM_SETSEL, 0, -1);
    DWORD start = 99, end = 99;
    CHECK(SendMessageA(edit, EM_GETSEL, WPARAM(&start), LPARAM(&end)) == MAKELONG(0, 6));
    CHECK(start == 0 && end == 6);
    SDL_Event input{};
    input.type = SDL_EVENT_TEXT_INPUT;
    input.text.text = "新";
    input.text.windowID = SDL_GetWindowID(desktop().sdl);
    CHECK(key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_N, input.text.windowID) && SDL_PushEvent(&input));
    CHECK(key(SDL_EVENT_KEY_UP, SDL_SCANCODE_N, input.text.windowID));
    dispatch(h);
    CHECK(SendMessageA(edit, 0x4b5, sizeof(value), LPARAM(value)) == 3 && !std::strcmp(value, "新"));
    SendMessageA(edit, EM_LIMITTEXT, 5, 0);
    CHECK(press(SDL_SCANCODE_X) && press(SDL_SCANCODE_Y) && press(SDL_SCANCODE_Z));
    dispatch(h);
    CHECK(GetWindowTextA(edit, value, sizeof(value)) == 5 && !std::strcmp(value, "新xy"));
    CHECK(edit_commits(h, edit));

    // Provisional composition is visible but must not appear in the
    // committed value or submit/cancel the dialog with the IME's key.
    SendMessageA(edit, EM_LIMITTEXT, 0, 0);
    CHECK(edit_composition(h, edit));
    set_edit_units(edit, 3);
    CHECK(SetWindowTextA(edit, "中📁文") && GetWindowTextLengthA(edit) == 7);
    SDL_Event preedit{};
    preedit.type = SDL_EVENT_TEXT_EDITING;
    preedit.edit.windowID = input.text.windowID;
    preedit.edit.text = "ren";
    CHECK(SDL_PushEvent(&preedit) && press(SDL_SCANCODE_RETURN) && press(SDL_SCANCODE_ESCAPE));
    dispatch(h);
    CHECK(composing(edit) && IsWindowVisible(h) && GetFocus() == edit && GetWindowTextLengthA(edit) == 7);
    SendMessageA(edit, EM_SETSEL, 0, -1);
    CHECK(SDL_PushEvent(&input));
    dispatch(h);
    CHECK(!composing(edit) && GetWindowTextA(edit, value, sizeof(value)) == 3 && !std::strcmp(value, "新"));
    CHECK(SDL_PushEvent(&preedit));
    dispatch(h);
    CHECK(composing(edit));
    SetFocus(list);
    CHECK(!composing(edit));
    set_edit_units(edit, 0);

    // SDL can poll the click, physical key and IME commit in a single
    // batch. Focus must follow the click before choosing the input field.
    CHECK(SetWindowTextA(edit, ""));
    SetFocus(list);
    CHECK(!SDL_TextInputActive(desktop().sdl));
    // A remapped key and its repeat still leave text entry to SDL/IME.
    CHECK(click(edit) && key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, input.text.windowID, SDLK_Z));
    CHECK(key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, input.text.windowID, SDLK_Y, true));
    CHECK(SDL_PushEvent(&input) && key(SDL_EVENT_KEY_UP, SDL_SCANCODE_Y, input.text.windowID));
    dispatch(h);
    CHECK(GetFocus() == edit && GetWindowTextA(edit, value, sizeof(value)) == 3 && !std::strcmp(value, "新"));
    CHECK(click(list) && SDL_PushEvent(&input));
    dispatch(h);
    CHECK(GetFocus() == list && GetWindowTextA(edit, value, sizeof(value)) == 3 && !std::strcmp(value, "新"));
    CHECK(DestroyWindow(h) && !SDL_TextInputActive(desktop().sdl));
    return true;
}

bool hotkeys()
{
    HWND h = open(IDD_OPT_KEYBOARD);
    auto keybox = GetDlgItem(h, IDC_KEY_HOTKEY);
    CHECK(click(keybox) && key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LCTRL));
    CHECK(press(SDL_SCANCODE_F2) && key(SDL_EVENT_KEY_UP, SDL_SCANCODE_LCTRL));
    dispatch(h);
    CHECK(SendMessageA(keybox, HKM_GETHOTKEY, 0, 0) == MAKEWORD(VK_F2, HOTKEYF_CONTROL));
    CHECK(last.target == keybox && last.code == EN_CHANGE);
    CHECK(key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LCTRL));
    CHECK(key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, 0, SDLK_Z));
    CHECK(key(SDL_EVENT_KEY_UP, SDL_SCANCODE_Y) && key(SDL_EVENT_KEY_UP, SDL_SCANCODE_LCTRL));
    dispatch(h);
    CHECK(SendMessageA(keybox, HKM_GETHOTKEY, 0, 0) == MAKEWORD('Z', HOTKEYF_CONTROL));
    CHECK(last.target == keybox && last.code == EN_CHANGE);
    CHECK(DestroyWindow(h));
    return true;
}

bool painting()
{
    HWND h = open(248); // Original debug text window.
    CHECK(h);
    RECT first{5, 9, 30, 15}, second{15, 10, 24, 20}, area{};
    CHECK(InvalidateRect(h, &first, TRUE) && InvalidateRect(h, &second, FALSE));
    CHECK(GetUpdateRect(h, &area, FALSE) && area.left == 5 && area.top == 9 &&
          area.right == 30 && area.bottom == 20);
    PAINTSTRUCT ps{};
    auto dc = BeginPaint(h, &ps);
    CHECK(dc && ps.fErase && !GetUpdateRect(h, nullptr, FALSE));
    CHECK(SaveDC(dc) == 1 && SetViewportOrgEx(dc, 8, 10, nullptr));
    CHECK(SetWindowOrgEx(dc, 3, 1, nullptr));
    POINT p{5, 9};
    CHECK(DPtoLP(dc, &p, 1) && p.x == 0 && p.y == 0);
    CHECK(SetTextColor(dc, RGB(4, 5, 6)) == RGB(0, 0, 0));
    CHECK(SetBkColor(dc, RGB(108, 96, 84)) == RGB(255, 255, 255));
    CHECK(TextOutA(dc, 0, 0, "ABC", 3));
    CHECK(RestoreDC(dc, -1) && GetTextColor(dc) == RGB(0, 0, 0));
    CHECK(EndPaint(h, &ps) && !ReleaseDC(h, dc));
    CHECK(find(h)->text_runs.size() == 1 && find(h)->text_runs.at({5, 9}).value == "ABC");
    const int previous = paints;
    CHECK(PostMessageA(h, WM_PAINT, 0, 0));
    dispatch(h);
    CHECK(paints == previous + 1);
    CHECK(InvalidateRect(h, nullptr, TRUE) && BeginPaint(h, &ps) && EndPaint(h, &ps));
    CHECK(find(h)->text_runs.empty());

    // The engine paints its custom dropdown directly over the dialog.
    // Closing a visible popup needs a repaint even without a mouse move.
    for (DWORD style : {DWORD(WS_CHILD), DWORD(WS_CHILD | WS_VISIBLE)}) {
        auto list = CreateWindowExA(0, "ComboDropWin", "", style, 4, 12, 80, 40, h, nullptr, instance, nullptr);
        CHECK(list && ValidateRect(h, nullptr) && DestroyWindow(list));
        CHECK(bool(GetUpdateRect(h, nullptr, FALSE)) == bool(style & WS_VISIBLE));
    }
    CHECK(DestroyWindow(h));
    return true;
}

int modal_error;
INT_PTR CALLBACK modal(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_INITDIALOG) {
        if (IsWindowEnabled(GetParent(h))) modal_error = __LINE__;
        PostMessageA(h, WM_APP, 0, l);
        return TRUE;
    }
    if (msg == WM_APP) {
        auto button = GetDlgItem(h, IDC_EXCEPTION_OK);
        if (!IsWindowVisible(h) || GetFocus() != button) modal_error = __LINE__;
        if (l == 0) {
            if (DialogBoxParamA(instance, MAKEINTRESOURCEA(IDD_EXCEPTION_SIMPLE), h, modal, 1) != 77 ||
                GetFocus() != button || !IsWindowEnabled(h) || IsWindowEnabled(top)) modal_error = __LINE__;
            if (!press(SDL_SCANCODE_RETURN)) modal_error = __LINE__;
        } else if (!click(button)) modal_error = __LINE__;
        return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(w) == IDC_EXCEPTION_OK) return EndDialog(h, 77);
    return FALSE;
}

bool dialogs()
{
    SetFocus(top);
    CHECK(DialogBoxParamA(instance, MAKEINTRESOURCEA(IDD_EXCEPTION_SIMPLE), top, modal, 0) == 77);
    if (modal_error) std::fprintf(stderr, "modal callback line %d\n", modal_error);
    CHECK(!modal_error && IsWindowEnabled(top) && GetFocus() == top);
    CHECK(DialogBoxParamA(instance, MAKEINTRESOURCEA(65000), top, modal, 0) == -1);
    CHECK(IsWindowEnabled(top) && GetFocus() == top);
    PostQuitMessage(18);
    CHECK(DialogBoxParamA(instance, MAKEINTRESOURCEA(IDD_EXCEPTION_SIMPLE), top, modal, 0) == IDCANCEL);
    MSG msg;
    CHECK(PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE) && msg.message == WM_QUIT && msg.wParam == 18);

    int count = 0, controls = 0;
    for (int id = 1; id <= 4096; ++id) {
        if (!FindResourceA(instance, MAKEINTRESOURCEA(id), RT_DIALOG)) continue;
        HWND h = open(id);
        CHECK(h && IsWindowVisible(h));
        ++count;
        for (HWND child = GetWindow(h, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) ++controls;
        CHECK(DestroyWindow(h));
    }
    CHECK(count == 99 && controls == 1660);
    CHECK(desktop().windows.size() == 1 && desktop().popups.empty());
    std::printf("%d dialogs, %d controls, modal, keyboard, mouse, list, slider and edit checks passed\n", count, controls);
    return true;
}

bool wide_pages()
{
    CHECK(MoveWindow(top, 40, 20, 1280, 720, TRUE));
    for (int id : {IDD_OPT_CTRL_SP, IDD_MISSION_LOAD, IDD_MISSION_SAVE, 268}) {
        HWND h = open(id);
        RECT page{}, parent{};
        CHECK(h && GetWindowRect(h, &page) && GetWindowRect(top, &parent));
        CHECK(page.left - parent.left == 240 && page.top - parent.top == 60);
        CHECK(page.right - page.left == 800 && page.bottom - page.top == 600);
        CHECK(DestroyWindow(h));
    }
    return true;
}

bool prompts()
{
    HWND h = open(IDD_MSGBOX_3);
    HWND label = GetDlgItem(h, IDC_MSGBOX_TEXT);
    RECT dialog_rect{}, parent_rect{};
    CHECK(h && label && GetWindowRect(h, &dialog_rect) && GetWindowRect(top, &parent_rect));
    CHECK(std::abs(dialog_rect.left + dialog_rect.right - parent_rect.left - parent_rect.right) <= 1);
    CHECK(std::abs(dialog_rect.top + dialog_rect.bottom - parent_rect.top - parent_rect.bottom) <= 1);
    CHECK(SetWindowTextA(label, "Delete this save?\r\n\nScout trial"));
    auto r = desktop().renderer;
    auto previous = SDL_GetRenderTarget(r);
    auto target = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 800, 600);
    CHECK(target && SDL_SetRenderTarget(r, target));
    CHECK(SDL_SetRenderDrawColor(r, 0, 0, 0, 255) && SDL_RenderClear(r));
    draw_controls();
    auto pixels = SDL_RenderReadPixels(r, nullptr);
    POINT p{};
    CHECK(pixels && ClientToScreen(label, &p) && ScreenToClient(top, &p));
    auto bright = [&](int y) {
        for (int row = 0; row < 12; ++row) for (int x = 0; x < 155; ++x) {
            Uint8 red = 0;
            if (SDL_ReadSurfacePixel(pixels, p.x + x, p.y + y + row, &red, nullptr, nullptr, nullptr) &&
                red > 150) return true;
        }
        return false;
    };
    CHECK(bright(4) && !bright(21) && bright(38));
    SDL_DestroySurface(pixels);
    CHECK(SDL_SetRenderTarget(r, previous));
    SDL_DestroyTexture(target);
    SetFocus(h);
    CHECK(press(SDL_SCANCODE_RETURN));
    dispatch(h);
    CHECK(last.target == GetDlgItem(h, IDC_MSGBOX_OK) && last.id == IDC_MSGBOX_OK);
    CHECK(DestroyWindow(h));
    for (int id : {288, 289}) {
        h = open(id);
        auto cancel = GetDlgItem(h, IDCANCEL), yes = GetDlgItem(h, IDC_MSGBOX_OK);
        CHECK(cancel && yes && GetFocus() == cancel);
        const int before = commands;
        CHECK(key(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_RETURN, 0, SDLK_RETURN, true));
        CHECK(key(SDL_EVENT_KEY_UP, SDL_SCANCODE_RETURN));
        dispatch(h);
        CHECK(commands == before && GetFocus() == cancel);
        CHECK(press(SDL_SCANCODE_TAB));
        dispatch(h);
        CHECK(GetFocus() == yes);
        if (id == 289) {
            CHECK(press(SDL_SCANCODE_DOWN));
            dispatch(h);
            CHECK(GetFocus() == GetDlgItem(h, 1455));
            CHECK(press(SDL_SCANCODE_SPACE));
            dispatch(h);
            CHECK(commands == before + 1 && last.id == 1455);
        } else {
            CHECK(press(SDL_SCANCODE_RETURN));
            dispatch(h);
            CHECK(commands == before + 1 && last.id == IDC_MSGBOX_OK);
        }
        CHECK(press(SDL_SCANCODE_ESCAPE));
        dispatch(h);
        CHECK(commands == before + 2 && last.target == cancel);
        SetFocus(h);
        CHECK(press(SDL_SCANCODE_RETURN));
        dispatch(h);
        CHECK(commands == before + 3 && last.target == cancel);
        CHECK(DestroyWindow(h));
    }
    for (int id : {IDD_OPT_CTRL_SP, IDD_MISSION_ABORT, IDD_OPT_CTRL_GAME_MP}) {
        h = open(id);
        CHECK(h && GetDlgItem(h, 1670));
        SetFocus(h);
        const int before = commands;
        CHECK(press(SDL_SCANCODE_ESCAPE));
        dispatch(h);
        CHECK(commands == before + 1 && last.id == 1670 && last.target == GetDlgItem(h, 1670));
        CHECK(DestroyWindow(h));
    }
    return true;
}

bool cancel_commands()
{
    HWND h = open(269);
    HWND cancel = GetDlgItem(h, IDC_CANCEL);
    CHECK(h && cancel && !GetDlgItem(h, IDCANCEL));
    SetActiveWindow(h);
    SetFocus(h);
    // The owner-draw code replaces the template text with a localized caption.
    CHECK(SetWindowTextA(cancel, "Dismiss"));
    CHECK(press(SDL_SCANCODE_ESCAPE));
    int before = commands;
    dispatch(h);
    CHECK(commands == before + 1 && last.target == cancel && last.id == IDC_CANCEL && last.code == BN_CLICKED);
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = SDL_GetWindowID(desktop().sdl);
    CHECK(SDL_PushEvent(&close));
    dispatch(h);
    CHECK(IsWindow(top) && commands == before + 2 && last.target == cancel && last.id == IDC_CANCEL);
    CHECK(press(SDL_SCANCODE_RETURN));
    dispatch(h);
    CHECK(commands == before + 3 && last.id == IDOK);
    EnableWindow(cancel, FALSE);
    CHECK(press(SDL_SCANCODE_ESCAPE));
    dispatch(h);
    CHECK(commands == before + 3);
    EnableWindow(cancel, TRUE);
    ShowWindow(cancel, SW_HIDE);
    SendMessageA(h, WM_CLOSE, 0, 0);
    CHECK(commands == before + 3);
    ShowWindow(cancel, SW_SHOW);
    HWND standard = CreateWindowExA(0, "Button", "Cancel", WS_VISIBLE | WS_CHILD, 0, 0, 60, 24,
                                    h, HMENU(IDCANCEL), instance, nullptr);
    CHECK(standard && press(SDL_SCANCODE_ESCAPE));
    dispatch(h);
    CHECK(commands == before + 4 && last.target == standard && last.id == IDCANCEL);
    CHECK(DestroyWindow(h));

    // A different template uses the same ID for Quit. Esc must never click it.
    h = open(3014);
    CHECK(h && GetDlgItem(h, IDC_CANCEL));
    SetFocus(h);
    before = commands;
    CHECK(press(SDL_SCANCODE_ESCAPE));
    dispatch(h);
    CHECK(commands == before + 1 && last.id == IDCANCEL && !last.target);
    CHECK(DestroyWindow(h));
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    struct Cleanup { ~Cleanup() { shutdown(); } } done;
    instance = GetModuleHandleA(nullptr);
    WNDCLASSA wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = DefWindowProcA;
    wc.lpszClassName = "test-game";
    if (!RegisterClassA(&wc)) return 1;
    top = CreateWindowExA(0, wc.lpszClassName, "Dialogs", WS_VISIBLE, 40, 20, 800, 600,
                          nullptr, nullptr, instance, nullptr);
    if (!top) return 1;
    dispatch();
    if (!menu(argc == 2 ? argv[1] : nullptr) || !options() || !save() ||
        !hotkeys() || !painting() || !prompts() || !cancel_commands() || !dialogs() || !wide_pages()) return 1;
    return DestroyWindow(top) ? 0 : 1;
}
