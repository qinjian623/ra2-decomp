// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "capture.h"
#include "warp.h"
#include "../ddraw/ra2_ddraw.h"
#include "wayland_shm.h"
#include <ddraw.h>
#include <imm.h>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace ra2::window;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "desktop check %d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); \
    return false; } } while (false)

namespace {
constexpr char edits[] = "[Audio]\r\nSoundVolume=0.3\r\n[Hotkey]\r\nStopObject=0\r\n";
HWND top;
struct {
    int lost, gained, clicks, returns, chars, hotkeys, wheel, composition_ends;
    int down[256], up[256];
    POINT point, hover;
} seen{};

LRESULT CALLBACK procedure(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_ACTIVATEAPP: ++(w ? seen.gained : seen.lost); break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (w < 256) ++seen.down[w];
        if (w == VK_RETURN) ++seen.returns;
        break;
    case WM_KEYUP: case WM_SYSKEYUP:
        if (w < 256) ++seen.up[w];
        break;
    case WM_CHAR: case WM_SYSCHAR: if (w == '\r') ++seen.chars; break;
    case WM_HOTKEY: ++seen.hotkeys; break;
    case WM_IME_ENDCOMPOSITION: ++seen.composition_ends; break;
    case WM_MOUSEMOVE:
        seen.hover = {SHORT(LOWORD(l)), SHORT(HIWORD(l))};
        break;
    case WM_MOUSEWHEEL:
        seen.wheel += SHORT(HIWORD(w));
        seen.point = {SHORT(LOWORD(l)), SHORT(HIWORD(l))};
        ScreenToClient(h, &seen.point);
        break;
    case WM_COMMAND: if (LOWORD(w) == 22 && HIWORD(w) == BN_CLICKED) ++seen.clicks; break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN:
        ++seen.down[msg == WM_LBUTTONDOWN ? VK_LBUTTON : VK_RBUTTON];
        seen.point = {LOWORD(l), HIWORD(l)};
        break;
    case WM_LBUTTONUP: case WM_RBUTTONUP:
        ++seen.up[msg == WM_LBUTTONUP ? VK_LBUTTON : VK_RBUTTON];
        seen.point = {LOWORD(l), HIWORD(l)};
        break;
    }
    return DefWindowProcA(h, msg, w, l);
}

void dispatch()
{
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

template<class Ready>
bool until(Ready ready)
{
    auto end = SDL_GetTicks() + 2500;
    do {
        dispatch();
        if (ready()) return true;
        SDL_Delay(5);
    } while (SDL_GetTicks() < end);
    return false;
}

SDL_WindowID id() { return SDL_GetWindowID(desktop().sdl); }

// SDL_SyncWindow waits for geometry and mode, not the X11 FocusIn event.
// A real Enter cannot arrive from this window until the compositor gives
// it the keyboard. Don't inject a key while WM_ACTIVATEAPP is still pending.
bool wait_keyboard(const char* stage, bool full)
{
    auto& d = desktop();
    const bool dummy = !std::strcmp(driver(), "dummy");
    auto report = [&](const char* status) {
        std::fprintf(stderr, "%s: %s (%s) full=%d expected=%d keyboard=%d active=%d suspended=%d "
                             "top_active=%d top_focus=%d lost=%d gained=%d\n",
                     driver(), stage, status, bool(SDL_GetWindowFlags(d.sdl) & SDL_WINDOW_FULLSCREEN),
                     full, SDL_GetKeyboardFocus() == d.sdl, d.input_active, d.suspended,
                     GetActiveWindow() == top, GetFocus() == top, seen.lost, seen.gained);
    };
    bool pending = false;
    bool ready = until([&] {
        if (bool(SDL_GetWindowFlags(d.sdl) & SDL_WINDOW_FULLSCREEN) != full) return false;
        if ((dummy || SDL_GetKeyboardFocus() == d.sdl) && d.input_active && !d.suspended &&
            GetActiveWindow() == top && GetFocus() == top) return true;
        if (!pending) report("mode ready before keyboard");
        pending = true;
        return false;
    });
    if (!ready) report("timeout");
    return ready;
}

bool key(SDL_Scancode code, bool down = true, SDL_Keymod mods = 0, bool repeat = false)
{
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID = id();
    event.key.down = down;
    event.key.scancode = code;
    event.key.mod = mods;
    event.key.repeat = repeat;
    return SDL_PushEvent(&event);
}

bool focus(bool gain, SDL_WindowID target = 0)
{
    SDL_Event event{};
    event.type = gain ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
    event.window.windowID = target ? target : id();
    return SDL_PushEvent(&event);
}

bool mouse(float x, float y, bool down, int which = SDL_BUTTON_LEFT)
{
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.windowID = id();
    event.button.button = which;
    event.button.down = down;
    event.button.x = x;
    event.button.y = y;
    event.button.clicks = 1;
    return SDL_PushEvent(&event);
}

bool message_focus(HINSTANCE instance)
{
    seen = {};
    auto context = ImmGetContext(top);
    CHECK(context && GetFocus() == top);
    CHECK(key(SDL_SCANCODE_RIGHT));
    dispatch();
    CHECK(ImmSetOpenStatus(context, TRUE) && SDL_TextInputActive(desktop().sdl));
    COMPOSITIONFORM line{};
    line.dwStyle = CFS_RECT;
    line.rcArea = {23, 55, 520, 75};
    line.ptCurrentPos = {139, 55};
    CHECK(!ImmSetCompositionWindow(nullptr, &line) && !ImmSetCompositionWindow(context, nullptr));
    CHECK(ImmSetCompositionWindow(context, &line));
    SDL_Rect area{};
    int caret = 0;
    float left, top_y, right, bottom, cx, cy;
    CHECK(to_window(23, 55, &left, &top_y) && to_window(520, 75, &right, &bottom) &&
          to_window(139, 55, &cx, &cy));
    CHECK(SDL_GetTextInputArea(desktop().sdl, &area, &caret));
    CHECK(area.x == int(left) && area.y == int(top_y) && area.w == int(right-left) &&
          area.h == int(bottom-top_y) && caret == int(cx-left));
    line.rcArea.right = line.rcArea.left;
    CHECK(!ImmSetCompositionWindow(context, &line));
    SDL_Event preview{};
    preview.type = SDL_EVENT_TEXT_EDITING;
    preview.edit.windowID = id();
    preview.edit.text = "桥q";
    preview.edit.start = 1;
    CHECK(SDL_PushEvent(&preview) && key(SDL_SCANCODE_RETURN));
    CHECK(key(SDL_SCANCODE_RIGHT, true, 0, true) && key(SDL_SCANCODE_RIGHT, false));
    dispatch();
    // The game must still receive the release of an arrow held before editing.
    CHECK(seen.down[VK_RIGHT] == 1 && seen.up[VK_RIGHT] == 1 && !GetKeyState(VK_RIGHT));
    CHECK(ImmGetCompositionStringA(context, GCS_CURSORPOS, nullptr, 0) == 3);
    SDL_Event commit{};
    commit.type = SDL_EVENT_TEXT_INPUT;
    commit.text.windowID = id();
    commit.text.text = "桥";
    CHECK(SDL_PushEvent(&commit) && key(SDL_SCANCODE_RETURN, true, 0, true));
    CHECK(key(SDL_SCANCODE_RETURN, false));
    dispatch();
    CHECK(!composing(top) && ImmGetCompositionStringA(context, GCS_CURSORPOS, nullptr, 0) == 0);
    CHECK(!seen.returns && !seen.chars && !seen.up[VK_RETURN] && !GetKeyState(VK_RETURN));
    CHECK(key(SDL_SCANCODE_RETURN) && key(SDL_SCANCODE_RETURN, false));
    dispatch();
    CHECK(seen.returns == 1 && seen.chars == 1 && seen.up[VK_RETURN] == 1);

    // Holding Space to select a candidate must not click the next button.
    HWND button = CreateWindowExA(0, "Button", "Test", WS_VISIBLE | WS_CHILD,
                                  110, 80, 80, 24, top, HMENU(22), instance, nullptr);
    CHECK(button && SDL_PushEvent(&preview) && key(SDL_SCANCODE_SPACE));
    dispatch();
    CHECK(composing(top));
    const auto previous = seen.composition_ends;
    SetFocus(button);
    CHECK(!composing(top) && seen.composition_ends == previous + 1);
    CHECK(key(SDL_SCANCODE_SPACE, true, 0, true) && key(SDL_SCANCODE_SPACE, false));
    dispatch();
    CHECK(!seen.clicks && !GetKeyState(VK_SPACE) && !desktop().game_text.swallowed[VK_SPACE]);
    CHECK(key(SDL_SCANCODE_SPACE) && key(SDL_SCANCODE_SPACE, false));
    dispatch();
    CHECK(seen.clicks == 1);
    SetFocus(top);
    CHECK(DestroyWindow(button) && ImmGetCompositionStringA(context, GCS_CURSORPOS, nullptr, 0) == 0);
    CHECK(SDL_PushEvent(&preview));
    dispatch();
    // A dummy video backend may not itself provide an input method.
    // The local composition must still be retired exactly once.
    ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
    ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
    CHECK(!composing(top) && seen.composition_ends == previous + 2);
    CHECK(ImmGetCompositionStringA(context, GCS_CURSORPOS, nullptr, 0) == 0);
    CHECK(SDL_PushEvent(&preview));
    dispatch();
    CHECK(ImmAssociateContext(top, nullptr) == context);
    CHECK(!composing(top) && seen.composition_ends == previous + 3);
    CHECK(!ImmAssociateContext(top, context) && ImmGetContext(top) == context);
    CHECK(ImmGetCompositionStringA(context, GCS_CURSORPOS, nullptr, 0) == 0);
    CHECK(ImmSetOpenStatus(context, FALSE) && !SDL_TextInputActive(desktop().sdl));
    return true;
}

bool keypad()
{
    seen = {};
    struct Button { SDL_Scancode scan; int nav, num; };
    constexpr Button buttons[] = {
        {SDL_SCANCODE_KP_0, VK_INSERT, VK_NUMPAD0}, {SDL_SCANCODE_KP_1, VK_END, VK_NUMPAD1},
        {SDL_SCANCODE_KP_2, VK_DOWN, VK_NUMPAD2}, {SDL_SCANCODE_KP_3, VK_NEXT, VK_NUMPAD3},
        {SDL_SCANCODE_KP_4, VK_LEFT, VK_NUMPAD4}, {SDL_SCANCODE_KP_5, VK_CLEAR, VK_NUMPAD5},
        {SDL_SCANCODE_KP_6, VK_RIGHT, VK_NUMPAD6}, {SDL_SCANCODE_KP_7, VK_HOME, VK_NUMPAD7},
        {SDL_SCANCODE_KP_8, VK_UP, VK_NUMPAD8}, {SDL_SCANCODE_KP_9, VK_PRIOR, VK_NUMPAD9},
        {SDL_SCANCODE_KP_PERIOD, VK_DELETE, VK_DECIMAL}
    };
    for (auto b : buttons) {
        CHECK(key(b.scan) && key(b.scan, false, SDL_KMOD_NUM));
        dispatch();
        CHECK(seen.down[b.nav] == 1 && seen.up[b.nav] == 1 && !seen.down[b.num]);
        CHECK(key(b.scan, true, SDL_KMOD_NUM) && key(b.scan, false));
        dispatch();
        CHECK(seen.down[b.num] == 1 && seen.up[b.num] == 1 && !GetKeyState(b.num) && !GetKeyState(b.nav));
    }
    for (auto first : {SDL_SCANCODE_UP, SDL_SCANCODE_KP_8}) {
        const auto second = first == SDL_SCANCODE_UP ? SDL_SCANCODE_KP_8 : SDL_SCANCODE_UP;
        seen = {};
        CHECK(key(first) && key(second) && key(first, false, SDL_KMOD_NUM));
        dispatch();
        CHECK(seen.down[VK_UP] == 1 && !seen.up[VK_UP]);
        CHECK(GetKeyState(VK_UP) < 0 && GetAsyncKeyState(VK_UP) < 0);
        CHECK(key(second, true, SDL_KMOD_NUM, true) && key(second, false, SDL_KMOD_NUM));
        dispatch();
        CHECK(seen.down[VK_UP] == 2 && seen.up[VK_UP] == 1 && !seen.down[VK_NUMPAD8]);
        CHECK(!GetKeyState(VK_UP) && GetAsyncKeyState(VK_UP) >= 0);
    }
    seen = {};
    CHECK(key(SDL_SCANCODE_UP) && key(SDL_SCANCODE_KP_8, true, SDL_KMOD_NUM) && key(SDL_SCANCODE_UP, false));
    dispatch();
    CHECK(!GetKeyState(VK_UP) && GetKeyState(VK_NUMPAD8) < 0);
    CHECK(key(SDL_SCANCODE_KP_8, false));
    dispatch();
    CHECK(!GetKeyState(VK_NUMPAD8) && seen.up[VK_NUMPAD8] == 1);
    seen = {};
    CHECK(key(SDL_SCANCODE_KP_8) && key(SDL_SCANCODE_UP) && focus(false) && focus(true));
    CHECK(key(SDL_SCANCODE_KP_8, false) && key(SDL_SCANCODE_UP, false));
    CHECK(key(SDL_SCANCODE_KP_8, true, SDL_KMOD_NUM) && key(SDL_SCANCODE_KP_8, false));
    dispatch();
    CHECK(seen.down[VK_UP] == 1 && seen.up[VK_UP] == 1 && !GetKeyState(VK_UP));
    CHECK(seen.down[VK_NUMPAD8] == 1 && seen.up[VK_NUMPAD8] == 1);
    return true;
}

bool activation(HINSTANCE instance)
{
    seen = {};
    CHECK(key(SDL_SCANCODE_LCTRL) && key(SDL_SCANCODE_A));
    CHECK(mouse(160, 60, true, SDL_BUTTON_RIGHT));
    CHECK(key(SDL_SCANCODE_LALT, true, SDL_KMOD_ALT));
    CHECK(focus(false) && focus(false));
    CHECK(key(SDL_SCANCODE_B) && key(SDL_SCANCODE_B, false));
    dispatch();
    CHECK(!GetActiveWindow() && !GetFocus() && !GetCapture());
    CHECK(seen.lost == 1 && seen.gained == 0 && !seen.down['B'] && !seen.up['B']);
    for (int vk : {VK_CONTROL, int('A'), VK_MENU, VK_RBUTTON}) {
        CHECK(seen.down[vk] == 1 && seen.up[vk] == 1);
        CHECK(!GetKeyState(vk) && !GetAsyncKeyState(vk));
    }
    CHECK(focus(true) && focus(true));
    dispatch();
    CHECK(GetActiveWindow() == top && GetFocus() == top && seen.gained == 1);
    POINT pos{};
    CHECK(GetCursorPos(&pos) && ScreenToClient(top, &pos) && pos.x == 400 && pos.y == 300);

    HWND button = CreateWindowExA(0, "Button", "Test", WS_VISIBLE | WS_CHILD,
                                  110, 80, 80, 24, top, HMENU(22), instance, nullptr);
    CHECK(button);
    // The loss is queued before the window procedure has captured the mouse.
    CHECK(mouse(130, 90, true) && focus(false));
    dispatch();
    CHECK(!GetCapture() && !GetFocus() && !seen.clicks);
    CHECK(!(SendMessageA(button, BM_GETSTATE, 0, 0) & BST_PUSHED));
    CHECK(focus(true) && mouse(130, 90, false));
    dispatch();
    CHECK(GetFocus() == button && !seen.clicks);
    CHECK(key(SDL_SCANCODE_SPACE) && focus(false) && focus(true));
    dispatch();
    CHECK(!seen.clicks && !(SendMessageA(button, BM_GETSTATE, 0, 0) & BST_PUSHED));
    CHECK(mouse(130, 90, true) && mouse(130, 90, false));
    dispatch();
    CHECK(seen.clicks == 1 && !GetCapture());
    CHECK(DestroyWindow(button));

    HWND edit = CreateWindowExA(0, "Edit", "", WS_CHILD | WS_VISIBLE, 40, 60, 160, 20,
                                top, HMENU(23), instance, nullptr);
    CHECK(edit);
    SetFocus(edit);
    CHECK(SDL_TextInputActive(desktop().sdl));
    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = id();
    text.text.text = "8";
    CHECK(key(SDL_SCANCODE_KP_8, true, SDL_KMOD_NUM) && SDL_PushEvent(&text) &&
          key(SDL_SCANCODE_KP_8, false, SDL_KMOD_NUM));
    dispatch();
    char value[16]{};
    CHECK(GetWindowTextA(edit, value, sizeof(value)) == 1 && !std::strcmp(value, "8"));
    CHECK(key(SDL_SCANCODE_KP_4) && key(SDL_SCANCODE_KP_4, false));
    CHECK(key(SDL_SCANCODE_KP_PERIOD) && key(SDL_SCANCODE_KP_PERIOD, false));
    dispatch();
    CHECK(GetWindowTextLengthA(edit) == 0);
    CHECK(focus(false));
    dispatch();
    CHECK(!GetFocus() && !SDL_TextInputActive(desktop().sdl));
    CHECK(focus(true));
    dispatch();
    CHECK(GetFocus() == edit && SDL_TextInputActive(desktop().sdl));
    CHECK(focus(false));
    dispatch();
    CHECK(DestroyWindow(edit) && focus(true));
    dispatch();
    CHECK(GetFocus() == top && !SDL_TextInputActive(desktop().sdl));
    CHECK(focus(false, id() + 999));
    dispatch();
    CHECK(GetFocus() == top);
    return true;
}

bool resize(int width, int height)
{
    auto window = desktop().sdl;
    // The dummy and Wayland backends can resize around a stationary
    // pointer. X11 may send newer coordinates when the window moves.
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = id();
    motion.motion.x = 323.25f;
    motion.motion.y = 267.5f;
    CHECK(SDL_PushEvent(&motion));
    dispatch();
    seen.hover = {-1, -1};
    CHECK(SDL_SetWindowSize(window, width, height) && SDL_SyncWindow(window));
    const auto requested = SDL_GetTicks();
    bool retry = !std::strcmp(driver(), "x11");
    CHECK(until([&] {
        int w, h;
        if (!SDL_GetWindowSize(window, &w, &h)) return false;
        if (w == width && h == height) return true;
        // Xwayland can finish mapping the initial 800x600 window after
        // the first resize. Repeat that request once after mapping.
        if (retry && w == 800 && h == 600 && SDL_GetTicks() - requested > 100) {
            SDL_SetWindowSize(window, width, height);
            retry = false;
        }
        return false;
    }));
    float rx, ry, xnow, ynow;
    SDL_GetMouseState(&xnow, &ynow);
    const auto last = desktop().window_point;
    CHECK((last.x == motion.motion.x && last.y == motion.motion.y) || (last.x == xnow && last.y == ynow));
    CHECK(from_window(last.x, last.y, &rx, &ry));
    POINT pos{};
    CHECK(GetCursorPos(&pos) && ScreenToClient(top, &pos) && pos.x == int(rx) && pos.y == int(ry));
    CHECK(seen.hover.x == pos.x && seen.hover.y == pos.y);
    RECT game{};
    CHECK(GetClientRect(top, &game) && game.right == 800 && game.bottom == 600);
    float x, y, edge_x, edge_y;
    CHECK(to_window(400, 300, &x, &y) && to_window(0, 0, &edge_x, &edge_y));
    CHECK(std::abs(x - width / 2.0f) < 1 && std::abs(y - height / 2.0f) < 1);
    CHECK(std::abs((x - edge_x) * 3 - (y - edge_y) * 4) < 3);
    float bar_x = edge_x > 1 ? edge_x - .5f : x;
    float bar_y = edge_y > 1 ? edge_y - .5f : y;
    CHECK(edge_x > 1 || edge_y > 1);
    if (width < 800 && height < 600) {
        float right, bottom;
        CHECK(to_window(800, 600, &right, &bottom));
        motion.motion.x = std::ceil(right) - 1;
        motion.motion.y = std::ceil(bottom) - 1;
        CHECK(SDL_PushEvent(&motion));
        dispatch();
        CHECK(seen.hover.x == 799 && seen.hover.y == 599);
        CHECK(GetCursorPos(&pos) && ScreenToClient(top, &pos) && pos.x == 799 && pos.y == 599);
        --motion.motion.x;
        --motion.motion.y;
        CHECK(SDL_PushEvent(&motion));
        dispatch();
        CHECK(seen.hover.x < 799 && seen.hover.y < 599);
    }
    seen = {};
    CHECK(mouse(bar_x, bar_y, true) && mouse(bar_x, bar_y, false));
    dispatch();
    CHECK(!seen.down[VK_LBUTTON] && !seen.up[VK_LBUTTON]);
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = id();
    wheel.wheel.mouse_x = bar_x;
    wheel.wheel.mouse_y = bar_y;
    wheel.wheel.y = 1;
    CHECK(SDL_PushEvent(&wheel));
    dispatch();
    CHECK(!seen.wheel);
    wheel.wheel.mouse_x = x;
    wheel.wheel.mouse_y = y;
    CHECK(SDL_PushEvent(&wheel));
    dispatch();
    CHECK(seen.wheel == WHEEL_DELTA && std::abs(seen.point.x - 400) <= 1 && std::abs(seen.point.y - 300) <= 1);
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    CHECK(SDL_PushEvent(&wheel));
    dispatch();
    CHECK(!seen.wheel);
    CHECK(mouse(x, y, true) && mouse(x, y, false));
    dispatch();
    CHECK(seen.down[VK_LBUTTON] == 1 && seen.up[VK_LBUTTON] == 1);
    CHECK(std::abs(seen.point.x - 400) <= 1 && std::abs(seen.point.y - 300) <= 1);
    CHECK(mouse(x, y, true) && mouse(0, 0, false));
    dispatch();
    CHECK(seen.down[VK_LBUTTON] == 2 && seen.up[VK_LBUTTON] == 2);
    CHECK(seen.point.x < 800 && seen.point.y < 600 && !GetKeyState(VK_LBUTTON));

    // Drag into each bar, polling between motion and release as Scroll_AI does.
    for (bool leading : {true, false}) {
        const int button = leading ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        CHECK(mouse(x, y, true, button));
        dispatch();
        SetCapture(top);
        motion.motion.x = leading ? bar_x : width - bar_x;
        motion.motion.y = leading ? bar_y : height - bar_y;
        CHECK(SDL_PushEvent(&motion));
        dispatch();
        CHECK(GetCursorPos(&pos) && ScreenToClient(top, &pos));
        CHECK(pos.x == seen.hover.x && pos.y == seen.hover.y);
        if (edge_x > 1) CHECK(pos.x == (leading ? 0 : 799));
        else CHECK(pos.y == (leading ? 0 : 599));
        CHECK(mouse(motion.motion.x, motion.motion.y, false, button));
        dispatch();
        CHECK(seen.point.x == pos.x && seen.point.y == pos.y);
        CHECK(ReleaseCapture());
        CHECK(GetCursorPos(&pos) && ScreenToClient(top, &pos) && pos.x == 400 && pos.y == 300);
    }
    return true;
}

bool battle_pointer()
{
    auto window = desktop().sdl;
    static bool playing;
    set_battle_input([] { return playing; });
    CHECK(!SDL_GetWindowMouseRect(window));
    playing = true;
    dispatch();
    // The previous resize leaves a 800 x 600 game inside a 800 x 720 window.
    const auto* box = SDL_GetWindowMouseRect(window);
    CHECK(box && box->x == 0 && box->y == 60 && box->w == 800 && box->h == 600);
    CHECK(focus(false));
    dispatch();
    CHECK(!SDL_GetWindowMouseRect(window));
    CHECK(focus(true));
    dispatch();
    CHECK(SDL_GetWindowMouseRect(window));
    playing = false;
    dispatch();
    CHECK(!SDL_GetWindowMouseRect(window));
    playing = true;
    dispatch();
    CHECK(SDL_GetWindowMouseRect(window));
    set_battle_input(nullptr);
    CHECK(!SDL_GetWindowMouseRect(window));
    return true;
}

bool fullscreen(const char* program)
{
    seen = {};
    auto window = desktop().sdl;
    for (bool full : {true, false}) {
        CHECK(key(SDL_SCANCODE_LALT, true, SDL_KMOD_ALT));
        CHECK(key(SDL_SCANCODE_RETURN, true, SDL_KMOD_ALT));
        CHECK(key(SDL_SCANCODE_RETURN, true, SDL_KMOD_ALT, true));
        CHECK(key(SDL_SCANCODE_LALT, false) && key(SDL_SCANCODE_RETURN, false));
        CHECK(until([&] { return bool(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == full; }));
        CHECK(!seen.returns && !seen.chars && !seen.up[VK_RETURN]);
        CHECK(!GetKeyState(VK_MENU) && !GetKeyState(VK_RETURN));
        CHECK(GetSystemMetrics(SM_CXSCREEN) == 800 && GetSystemMetrics(SM_CYSCREEN) == 600);

        // Follow the menu's sequence. The child changes its own mode before
        // exiting, and the original window must still have the user's choice.
        const char* args[] = {program, "--menu-child", full ? "fullscreen" : "windowed", nullptr};
        auto preferences = [](SDL_Environment* env) {
            return SDL_SetEnvironmentVariable(env, "RA2_DESKTOP_TEST_EDITS", edits, true);
        };
        auto* child = full ? start_with_display_mode(args, preferences) : start_with_display_mode(args);
        CHECK(child);
        CHECK(!SDL_getenv("RA2_DESKTOP_TEST_EDITS"));
        ShowWindow(top, SW_HIDE);
        int code = -1;
        // As in trial.cpp, keep handling the hidden menu's focus events.
        while (!SDL_WaitProcess(child, false, &code)) {
            dispatch();
            SDL_Delay(25);
        }
        SDL_DestroyProcess(child);
        ShowWindow(top, SW_SHOWNORMAL);
        CHECK(code == 0);
        // Pump show and focus events before asking X11 to synchronize.
        CHECK(wait_keyboard("menu restored", full));
        CHECK(SDL_SyncWindow(window));
        CHECK(!seen.returns && !seen.chars && !seen.up[VK_RETURN]);
    }
    CHECK(key(SDL_SCANCODE_RETURN) && key(SDL_SCANCODE_RETURN, false));
    dispatch();
    if (seen.returns != 1 || seen.chars != 1 || seen.up[VK_RETURN] != 1)
        std::fprintf(stderr, "%s: Enter down=%d char=%d up=%d active=%d chord=%d lost=%d gained=%d\n",
                     driver(), seen.returns, seen.chars, seen.up[VK_RETURN], desktop().input_active,
                     desktop().fullscreen_chord, seen.lost, seen.gained);
    CHECK(seen.returns == 1 && seen.chars == 1 && seen.up[VK_RETURN] == 1);
    CHECK(RegisterHotKey(top, 47, MOD_ALT, VK_RETURN));
    CHECK(key(SDL_SCANCODE_RETURN, true, SDL_KMOD_ALT) && key(SDL_SCANCODE_RETURN, false));
    dispatch();
    CHECK(seen.hotkeys == 1 && !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
    CHECK(UnregisterHotKey(top, 47));
    return true;
}

bool check_uploads(IDirectDraw* dd, IDirectDrawSurface* primary, int width, int height)
{
    DDSURFACEDESC spec{};
    spec.dwSize = sizeof(spec);
    spec.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    spec.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    spec.dwWidth = width;
    spec.dwHeight = height;
    IDirectDrawSurface* source = nullptr;
    CHECK(dd->CreateSurface(&spec, &source, nullptr) == DD_OK);
    std::vector<unsigned short> expected(width * height, 0x07e0);
    auto displayed = [&] {
        std::vector<unsigned short> actual;
        int w, h;
        return capture_frame(actual, w, h) && w == width && h == height && actual == expected;
    };
    auto show = [&] {
        DDSURFACEDESC locked{};
        locked.dwSize = sizeof(locked);
        CHECK(source->Lock(nullptr, &locked, DDLOCK_WRITEONLY, nullptr) == DD_OK);
        for (int y = 0; y < height; ++y)
            std::memcpy(static_cast<Uint8*>(locked.lpSurface) + y * locked.lPitch,
                        expected.data() + y * width, width * 2);
        CHECK(source->Unlock(locked.lpSurface) == DD_OK);
        ra2_ddraw_begin_frame();
        CHECK(primary->Blt(nullptr, source, nullptr, 0, nullptr) == DD_OK);
        CHECK(ra2_ddraw_end_frame());
        CHECK(displayed());
        return true;
    };
    // Distinguish channel order, top/bottom rows and the row pitch of
    // partial updates spanning different 64-line bands.
    for (int i = 0; i < 65536; ++i) expected[i] = i;
    CHECK(show());
    expected[0] = 0xf800;
    expected[65 * width + 121] = 0x001f;
    expected[70 * width + width - 3] = 0xffff;
    expected[width * (height - 1)] = 0;
    expected.back() = 0x001f;
    CHECK(show() && show());

    // Move a cursor between opposite corners. The two bounded locks must
    // update both ends of the texture without displaying an empty frame.
    const auto before = presentations();
    {
        ra2::ddraw::DisplayFrame frame;
        DDSURFACEDESC lock{};
        lock.dwSize = sizeof(lock);
        {
            ra2::ddraw::CursorPixels erase({-7, -9, 8, 10});
            CHECK(primary->Lock(nullptr, &lock, DDLOCK_WAIT, nullptr) == DD_OK);
            *static_cast<unsigned short*>(lock.lpSurface) = 0x07e0;
            CHECK(primary->Unlock(nullptr) == DD_OK);
        }
        {
            ra2::ddraw::CursorPixels draw({width - 1, height - 1, 20, 20});
            CHECK(primary->Lock(nullptr, &lock, DDLOCK_WAIT, nullptr) == DD_OK);
            auto* line = static_cast<Uint8*>(lock.lpSurface) + (height - 1) * lock.lPitch;
            reinterpret_cast<unsigned short*>(line)[width - 1] = 0xf800;
            CHECK(primary->Unlock(nullptr) == DD_OK);
        }
        CHECK(presentations() == before && displayed());
    }
    expected.front() = 0x07e0;
    expected.back() = 0xf800;
    CHECK(presentations() == before + 1 && displayed());
    CHECK(source->Release() == 0);
    return true;
}

bool direct_draw()
{
    IDirectDraw* dd = nullptr;
    CHECK(DirectDrawCreate(nullptr, &dd, nullptr) == DD_OK);
    CHECK(dd->SetCooperativeLevel(top, DDSCL_NORMAL) == DD_OK);
    auto full = [](bool expected) {
        return until([&] { return bool(SDL_GetWindowFlags(desktop().sdl) & SDL_WINDOW_FULLSCREEN) == expected; });
    };
    for (int width : {800, 1280, 800}) {
        int height = width == 800 ? 600 : 720;
        CHECK(dd->SetDisplayMode(width, height, 16) == DD_OK);
        CHECK(MoveWindow(top, 11, 27, width, height, FALSE));
        const auto id = SDL_GetDisplayForWindow(desktop().sdl);
        const auto* mode = id ? SDL_GetCurrentDisplayMode(id) : nullptr;
        DWORD rate = 0;
        CHECK(dd->GetMonitorFrequency(&rate) == DD_OK && rate > 0);
        if (mode && mode->refresh_rate > 0) CHECK(rate == DWORD(mode->refresh_rate + 0.5f));
        RECT game{};
        CHECK(GetClientRect(top, &game) && game.right == width && game.bottom == height);
        DDSURFACEDESC d{};
        d.dwSize = sizeof(d);
        d.dwFlags = DDSD_CAPS;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        IDirectDrawSurface* primary = nullptr;
        CHECK(dd->CreateSurface(&d, &primary, nullptr) == DD_OK);
        DDBLTFX effect{};
        effect.dwSize = sizeof(effect);
        effect.dwFillColor = 0x07e0;
        const auto before = presentations();
        CHECK(primary->Blt(nullptr, nullptr, nullptr, DDBLT_COLORFILL, &effect) == DD_OK);
        CHECK(presentations() > before && desktop().texture);
        CHECK(check_uploads(dd, primary, width, height));
        CHECK(SDL_SyncWindow(desktop().sdl));
        dispatch();
        if (const char* scale = SDL_getenv("RA2_TEST_GL_SCALE")) {
            auto& d = desktop();
            CHECK(!std::strcmp(SDL_GetRendererName(d.renderer), "opengl"));
            // The SDL fallback would keep RGB565 as the public format.
            CHECK(d.texture && d.texture->format == SDL_PIXELFORMAT_XRGB8888);
            if (!std::strcmp(driver(), "wayland")) {
                int ww, wh, rw, rh;
                CHECK(SDL_GetWindowSize(d.sdl, &ww, &wh));
                CHECK(SDL_GetRenderOutputSize(d.renderer, &rw, &rh));
                const auto factor = SDL_atof(scale);
                CHECK(std::abs(rw - ww * factor) <= 1 && std::abs(rh - wh * factor) <= 1);
            }
        }
        float x, y;
        CHECK(to_window(width - 15.5f, height - 8.5f, &x, &y));
        CHECK(mouse(x, y, true) && mouse(x, y, false));
        dispatch();
        CHECK(seen.point.x == width - 16 && seen.point.y == height - 9);
        CHECK(primary->Release() == 0);
    }
    auto toggle = [] {
        return key(SDL_SCANCODE_RETURN, true, SDL_KMOD_ALT) && key(SDL_SCANCODE_RETURN, false);
    };
    // Normal cooperative mode should leave the user's own choice alone.
    CHECK(toggle() && full(true));
    CHECK(dd->SetCooperativeLevel(top, DDSCL_NORMAL) == DD_OK && full(true));
    CHECK(dd->RestoreDisplayMode() == DD_OK && full(true));
    CHECK(toggle() && full(false));
    const auto flags = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    CHECK(dd->SetCooperativeLevel(top, flags) == DD_OK && full(true));
    CHECK(toggle() && full(false));
    CHECK(dd->SetCooperativeLevel(top, flags) == DD_OK && full(true));
    CHECK(dd->RestoreDisplayMode() == DD_OK && full(false));
    CHECK(dd->SetCooperativeLevel(top, flags) == DD_OK && full(true));
    CHECK(dd->SetCooperativeLevel(top, DDSCL_NORMAL) == DD_OK && full(false));
    CHECK(dd->SetCooperativeLevel(top, flags) == DD_OK && full(true));
    CHECK(dd->Release() == 0 && full(false));
    return true;
}

bool time_warp()
{
    constexpr int w = 122, h = 67, pitch = w + 6;
    std::vector<unsigned short> source(pitch * h), dest(w * h, 0x1234);
    std::vector<float> sine(10240);
    for (int i = 0; i < pitch * h; ++i) source[i] = static_cast<unsigned short>(i * 593);
    for (int i = 0; i < 10240; ++i) sine[i] = std::sin(i * (3.141592653589793 / 4096));
    auto draw = [&](float phase, int pad) {
        return warp_frame(dest.data(), source.data(), 137, w, h, pad, pitch, phase, sine.data());
    };
    CHECK(!draw(0, 2));
    CHECK(!draw(-1, 0));
    CHECK(std::all_of(dest.begin(), dest.end(), [](auto p) { return p == 0x1234; }));
    if (!draw(0, 0)) {
        CHECK(!SDL_getenv("RA2_TEST_GL_WARP"));
        CHECK(std::all_of(dest.begin(), dest.end(), [](auto p) { return p == 0x1234; }));
        return true;
    }

    constexpr int cx = w / 2, cy = h / 2;
    for (float phase : {0.0f, 0.192f, 1.64f}) {
        // The source surface is repainted halfway through the effect.
        std::reverse(source.begin(), source.end());
        CHECK(draw(phase, 0));
        for (int y = -cy; y < h - cy; ++y) {
            for (int x = -cx; x < w - cx; ++x) {
                float f = (1.0f - float(x * x + y * y) / (cx * cx + cy * cy)) * 5;
                int t = int(phase * f * f * float(8192 / 3.141592653589793));
                int i = std::min(8191, (t / 2) % 8192 + (t % 2));
                float s = sine[i], c = sine[i + 2048];
                int u = std::clamp(int(c * x + s * y + cx), 0, w - 1);
                int v = std::clamp(int(c * y - s * x + cy), 0, h - 1);
                int p = source[v * pitch + u];
                auto fade = [](int a, int max) { return a + ((max - a) * 137 >> 8); };
                int color = (fade(p >> 11, 31) << 11) | (fade((p >> 5) & 63, 63) << 5) | fade(p & 31, 31);
                CHECK(dest[(y + cy) * w + x + cx] == color);
            }
        }
    }
    release_warp();
    CHECK(draw(0, 0));
    release_warp();
    std::printf("%s: RGB565 time warp pixels and resource recreation passed\n", driver());
    return true;
}

bool run(const char* program, const char* isolated_driver, const char* child_mode = nullptr)
{
    WNDCLASSA wc{};
    wc.lpfnWndProc = procedure;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "desktop-test";
    CHECK(RegisterClassA(&wc));
    top = CreateWindowExA(0, wc.lpszClassName, "Window test", 0,
                          11, 27, 800, 600, nullptr, nullptr, wc.hInstance, nullptr);
    CHECK(top);
    POINT pointer{};
    CHECK(GetCursorPos(&pointer) && pointer.x == 411 && pointer.y == 327);
    CHECK(MoveWindow(top, 17, 22, 640, 480, FALSE));
    CHECK(GetCursorPos(&pointer) && pointer.x == 337 && pointer.y == 262);
    CHECK(MoveWindow(top, 11, 27, 800, 600, FALSE));
    CHECK(GetCursorPos(&pointer) && pointer.x == 411 && pointer.y == 327);
    ShowWindow(top, SW_NORMAL);
    CHECK(SDL_SyncWindow(desktop().sdl));
    dispatch();
    if (child_mode) {
        const bool expected = !std::strcmp(child_mode, "fullscreen");
        const auto* values = SDL_getenv("RA2_DESKTOP_TEST_EDITS");
        CHECK(expected ? values && !std::strcmp(values, edits) : !values);
        auto full = [] { return bool(SDL_GetWindowFlags(desktop().sdl) & SDL_WINDOW_FULLSCREEN); };
        CHECK(wait_keyboard("child shown", expected));
        CHECK(GetSystemMetrics(SM_CXSCREEN) == 800 && GetSystemMetrics(SM_CYSCREEN) == 600);
        CHECK(key(SDL_SCANCODE_RETURN, true, SDL_KMOD_ALT) && key(SDL_SCANCODE_RETURN, false));
        CHECK(until([&] { return full() != expected; }));
        CHECK(DestroyWindow(top));
        return true;
    }
    if (isolated_driver) {
        CHECK(!std::strcmp(driver(), isolated_driver));
        CHECK(until([] { return SDL_GetKeyboardFocus() == desktop().sdl; }));
    }
    CHECK(time_warp());
    CHECK(activation(wc.hInstance));
    CHECK(message_focus(wc.hInstance));
    CHECK(keypad());
    CHECK(resize(1200, 720) && resize(584, 492) && resize(800, 720));
    // The dummy driver does not implement pointer confinement.
    if (isolated_driver) CHECK(battle_pointer());
    CHECK(fullscreen(program));
    CHECK(direct_draw());
    if (SDL_getenv("RA2_TEST_GL_SCALE")) report_renderer();
    if (isolated_driver) {
        // Transfer real keyboard focus inside the private test compositor.
        CHECK(SDL_SyncWindow(desktop().sdl));
        SDL_Window* second = SDL_CreateWindow("Focus test", 240, 140, 0);
        CHECK(second);
        wayland::Screen focus_screen;
        if (!std::strcmp(driver(), "wayland")) {
            // Request a real surface for focus without implicitly loading GL
            // via SDL_GetWindowSurface on the second window.
            auto* renderer = focus_screen.open(second, 240, 140);
            bool pending = false;
            CHECK(renderer && SDL_RenderClear(renderer) && SDL_RenderPresent(renderer));
            CHECK(focus_screen.show(pending) && !pending);
        } else {
            CHECK(SDL_GetWindowSurface(second) && SDL_UpdateWindowSurface(second));
        }
        CHECK(until([&] { return SDL_GetKeyboardFocus() == second && !GetFocus(); }));
        focus_screen.close();
        SDL_DestroyWindow(second);
        CHECK(until([] { return SDL_GetKeyboardFocus() == desktop().sdl && GetFocus() == top; }));
    }
    std::printf("%s: activation, capture, edit focus, letterboxing and fullscreen passed\n", driver());
    CHECK(DestroyWindow(top));
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    struct Cleanup { ~Cleanup() { shutdown(); } } done;
    if (argc == 3 && !std::strcmp(argv[1], "--menu-child"))
        return run(argv[0], nullptr, argv[2]) ? 0 : 1;
    return run(argv[0], argc > 1 ? argv[1] : nullptr) ? 0 : 1;
}
