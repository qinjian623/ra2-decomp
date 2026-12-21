// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "internal.h"
#include "capture.h"

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "window check %d: %s\n", __LINE__, #expr); \
    return 1; } } while (false)

namespace {
int created, destroyed, ticks, character, hotkey, dialog_command;
int modifier, presses, releases;
bool shifted, modified;
std::vector<int> wheel_steps;
LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_CREATE: ++created; break;
    case WM_DESTROY: ++destroyed; break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (w == 'A') shifted = GetKeyState(VK_SHIFT) < 0;
        if (w == 'X') modified = GetKeyState(modifier) < 0;
        if (int(w) == modifier) ++presses;
        break;
    case WM_KEYUP: case WM_SYSKEYUP:
        if (int(w) == modifier) ++releases;
        break;
    case WM_MOUSEWHEEL: wheel_steps.push_back(SHORT(HIWORD(w))); break;
    case WM_CHAR: character = int(w); break;
    case WM_HOTKEY: hotkey = int(w); break;
    }
    return DefWindowProcA(window, msg, w, l);
}
std::vector<UINT> clicks;
int list_double_clicks;
LRESULT CALLBACK mouse_proc(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    if (msg >= WM_LBUTTONDOWN && msg <= WM_MBUTTONDBLCLK) clicks.push_back(msg);
    if (msg == WM_COMMAND && LOWORD(w) == 80 && HIWORD(w) == LBN_DBLCLK) ++list_double_clicks;
    return procedure(window, msg, w, l);
}

INT_PTR CALLBACK dialog(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_INITDIALOG) return TRUE;
    if (msg == WM_COMMAND) {
        dialog_command = LOWORD(w);
        if (l == LPARAM(GetDlgItem(h, 1006))) return EndDialog(h, dialog_command);
    }
    return FALSE;
}
void CALLBACK on_timer(HWND h, UINT, UINT_PTR id, DWORD)
{
    if (KillTimer(h, id)) ++ticks;
}
void dispatch()
{
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}
bool event(Uint32 type, SDL_Scancode code = SDL_SCANCODE_UNKNOWN, bool repeat = false,
           SDL_Keycode symbol = SDLK_UNKNOWN, SDL_Keymod mods = 0)
{
    SDL_Event item{};
    item.type = type;
    item.key.scancode = code;
    item.key.key = symbol;
    item.key.mod = mods;
    item.key.down = type == SDL_EVENT_KEY_DOWN;
    item.key.repeat = repeat;
    return SDL_PushEvent(&item);
}
bool wheel(float vertical, bool flipped = false, float horizontal = 0)
{
    SDL_Event item{};
    item.type = SDL_EVENT_MOUSE_WHEEL;
    item.wheel.windowID = SDL_GetWindowID(ra2::window::desktop().sdl);
    item.wheel.x = horizontal;
    item.wheel.y = vertical;
    item.wheel.direction = flipped ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL;
    return ra2::window::to_window(300, 220, &item.wheel.mouse_x, &item.wheel.mouse_y) &&
           SDL_PushEvent(&item);
}
bool double_click(Uint8 button, float x, float y)
{
    SDL_Event item{};
    item.button.windowID = SDL_GetWindowID(ra2::window::desktop().sdl);
    item.button.button = button;
    if (!ra2::window::to_window(x, y, &item.button.x, &item.button.y)) return false;
    for (int click = 1; click <= 2; ++click) {
        item.button.clicks = click;
        item.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        item.button.down = true;
        if (!SDL_PushEvent(&item)) return false;
        item.type = SDL_EVENT_MOUSE_BUTTON_UP;
        item.button.down = false;
        if (!SDL_PushEvent(&item)) return false;
    }
    return true;
}

int test_clicks(HWND top, bool double_clicks)
{
    // Replacing the WndProc does not change the registered class style.
    CHECK(SetWindowLongA(top, GWL_WNDPROC, LONG(mouse_proc)) == LONG(procedure));
    constexpr struct { Uint8 button; UINT down, up, dbl; } buttons[] = {
        {SDL_BUTTON_LEFT, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK},
        {SDL_BUTTON_RIGHT, WM_RBUTTONDOWN, WM_RBUTTONUP, WM_RBUTTONDBLCLK},
        {SDL_BUTTON_MIDDLE, WM_MBUTTONDOWN, WM_MBUTTONUP, WM_MBUTTONDBLCLK}
    };
    for (auto b : buttons) {
        clicks.clear();
        CHECK(double_click(b.button, 360, 240));
        dispatch();
        CHECK((clicks == std::vector<UINT>{b.down, b.up, double_clicks ? b.dbl : b.down, b.up}));
    }
    // Explicit messages must not be rewritten by SDL input routing.
    clicks.clear();
    CHECK(PostMessageA(top, WM_LBUTTONDBLCLK, MK_LBUTTON, 0));
    dispatch();
    CHECK((clicks == std::vector<UINT>{WM_LBUTTONDBLCLK}));

    auto list = CreateWindowExA(0, "ListBox", "", WS_VISIBLE | WS_CHILD | LBS_NOTIFY,
                                10, 10, 180, 54, top, HMENU(80), GetModuleHandleA(nullptr), nullptr);
    auto edit = CreateWindowExA(0, "Edit", "sample", WS_VISIBLE | WS_CHILD,
                                10, 70, 180, 28, top, HMENU(81), GetModuleHandleA(nullptr), nullptr);
    CHECK(list && edit && SendMessageA(list, LB_ADDSTRING, 0, LPARAM("row")) == 0);
    list_double_clicks = 0;
    CHECK(double_click(SDL_BUTTON_LEFT, 25, 18) && double_click(SDL_BUTTON_LEFT, 26, 80));
    dispatch();
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 0 && list_double_clicks == 1);
    CHECK(GetFocus() == edit && SendMessageA(edit, EM_GETSEL, 0, 0) == MAKELRESULT(0, 6));
    CHECK(!GetCapture() && DestroyWindow(edit) && DestroyWindow(list));
    CHECK(SetWindowLongA(top, GWL_WNDPROC, LONG(procedure)) == LONG(mouse_proc));
    return 0;
}

int test_input()
{
    wheel_steps.clear();
    CHECK(wheel(0, false, 2) && wheel(.25f) && wheel(.5f));
    dispatch();
    CHECK(wheel_steps.empty());
    CHECK(wheel(.25f) && wheel(-2.5f) && wheel(-.5f) && wheel(-2, true));
    dispatch();
    CHECK((wheel_steps == std::vector<int>{WHEEL_DELTA, -WHEEL_DELTA, -WHEEL_DELTA,
                                          -WHEEL_DELTA, WHEEL_DELTA, WHEEL_DELTA}));
    wheel_steps.clear();
    CHECK(wheel(.75f) && wheel(-.75f) && wheel(.75f));
    CHECK(event(SDL_EVENT_WINDOW_FOCUS_LOST) && event(SDL_EVENT_WINDOW_FOCUS_GAINED));
    CHECK(wheel(.25f) && wheel(-.25f));
    dispatch();
    CHECK(wheel_steps.empty());
    for (int n = 0; n < 10; ++n) CHECK(wheel(.1f, true));
    dispatch();
    CHECK((wheel_steps == std::vector<int>{-WHEEL_DELTA}));

    // Press both sides, lift the first, then use the second in a chord.
    constexpr struct { SDL_Scancode first, second; int vk; } pairs[] = {
        {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, VK_SHIFT},
        {SDL_SCANCODE_RCTRL, SDL_SCANCODE_LCTRL, VK_CONTROL},
        {SDL_SCANCODE_LALT, SDL_SCANCODE_RALT, VK_MENU}
    };
    for (auto pair : pairs) {
        modifier = pair.vk;
        presses = releases = 0;
        modified = false;
        CHECK(event(SDL_EVENT_KEY_DOWN, pair.first) && event(SDL_EVENT_KEY_DOWN, pair.first, true));
        CHECK(event(SDL_EVENT_KEY_DOWN, pair.second) && event(SDL_EVENT_KEY_UP, pair.first));
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_X) && event(SDL_EVENT_KEY_UP, SDL_SCANCODE_X));
        dispatch();
        CHECK(modified && presses == 1 && releases == 0);
        CHECK(GetKeyState(modifier) < 0 && GetAsyncKeyState(modifier) < 0);
        CHECK(event(SDL_EVENT_KEY_UP, pair.second));
        dispatch();
        CHECK(releases == 1 && !GetKeyState(modifier) && GetAsyncKeyState(modifier) >= 0);

        CHECK(event(SDL_EVENT_KEY_DOWN, pair.first) && event(SDL_EVENT_KEY_DOWN, pair.second));
        CHECK(event(SDL_EVENT_WINDOW_FOCUS_LOST) && event(SDL_EVENT_WINDOW_FOCUS_GAINED));
        CHECK(event(SDL_EVENT_KEY_DOWN, pair.second, true) && event(SDL_EVENT_KEY_UP, pair.first));
        dispatch();
        CHECK(presses == 2 && releases == 2 && !GetKeyState(modifier) && !GetAsyncKeyState(modifier));
        CHECK(event(SDL_EVENT_KEY_DOWN, pair.second) && event(SDL_EVENT_KEY_UP, pair.second));
        dispatch();
        CHECK(presses == 3 && releases == 3);
    }
    modifier = 0;
    return 0;
}

int test_layout(HWND top)
{
    auto next = [](UINT message, int vk, SDL_Scancode scan, bool repeat = false) {
        MSG key{};
        return PeekMessageA(&key, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE) &&
               key.message == message && key.wParam == WPARAM(vk) && (HIWORD(key.lParam) & 255) == scan &&
               (message == WM_KEYUP || message == WM_SYSKEYUP || bool(key.lParam & 0x40000000) == repeat);
    };

    // German Z on the US Y position. Switching layouts mid-press cannot
    // redirect repeats or the release, and lParam must still identify Y.
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, false, SDLK_Z));
    CHECK(next(WM_KEYDOWN, 'Z', SDL_SCANCODE_Y));
    CHECK(GetKeyState('Z') < 0 && GetAsyncKeyState('Z') < 0 && GetKeyState('Y') >= 0);
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, true, SDLK_Y));
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_Y));
    CHECK(next(WM_KEYDOWN, 'Z', SDL_SCANCODE_Y, true) && next(WM_KEYUP, 'Z', SDL_SCANCODE_Y));
    CHECK(GetKeyState('Z') >= 0 && GetAsyncKeyState('Z') >= 0);

    constexpr struct { SDL_Scancode scan; SDL_Keycode symbol; SDL_Keymod mods; int vk; } cases[] = {
        {SDL_SCANCODE_Z, 'Y', SDL_KMOD_SHIFT, 'Y'},
        {SDL_SCANCODE_SEMICOLON, SDLK_M, 0, 'M'},
        {SDL_SCANCODE_M, ',', SDL_KMOD_SHIFT, VK_OEM_COMMA},
        {SDL_SCANCODE_M, ',', SDL_KMOD_LALT, VK_OEM_COMMA},
        {SDL_SCANCODE_M, ',', SDL_KMOD_RALT, 'M'}, {SDL_SCANCODE_M, ',', SDL_KMOD_MODE, 'M'},
        {SDL_SCANCODE_M, 0x044c, SDL_KMOD_CTRL, 'M'}, {SDL_SCANCODE_M, 0xff0c, 0, 'M'},
        {SDL_SCANCODE_PERIOD, ':', 0, VK_OEM_PERIOD},
        {SDL_SCANCODE_SLASH, '-', 0, VK_OEM_MINUS}, {SDL_SCANCODE_RIGHTBRACKET, '+', 0, VK_OEM_PLUS},
        {SDL_SCANCODE_F, '/', 0, VK_OEM_2}, {SDL_SCANCODE_V, '.', 0, VK_OEM_PERIOD},
        {SDL_SCANCODE_4, 39, 0, '4'}, {SDL_SCANCODE_6, '-', SDL_KMOD_CTRL, '6'},
        {SDL_SCANCODE_KP_PERIOD, ',', SDL_KMOD_NUM, VK_DECIMAL},
        {SDL_SCANCODE_1, '0', 0, '0'}, {SDL_SCANCODE_0, '3', 0, '3'},
        {SDL_SCANCODE_Y, SDLK_UNKNOWN, 0, 'Y'}, {SDL_SCANCODE_Y, 0x043d, 0, 'Y'},
        {SDL_SCANCODE_Y, SDLK_Z, SDL_KMOD_MODE, 'Y'}, {SDL_SCANCODE_Y, SDLK_Z, SDL_KMOD_RALT, 'Y'},
        {SDL_SCANCODE_KP_2, '3', SDL_KMOD_NUM, VK_NUMPAD2}, {SDL_SCANCODE_KP_2, '3', 0, VK_DOWN}
    };
    for (auto item : cases) {
        CHECK(event(SDL_EVENT_KEY_DOWN, item.scan, false, item.symbol, item.mods));
        CHECK(event(SDL_EVENT_KEY_UP, item.scan));
        CHECK(next(item.mods & SDL_KMOD_ALT ? WM_SYSKEYDOWN : WM_KEYDOWN, item.vk, item.scan));
        CHECK(next(WM_KEYUP, item.vk, item.scan));
    }

    // Hold all three AZERTY positions at once, then switch back to US.
    // Releasing M must leave the comma and semicolon independently held.
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_SEMICOLON, false, SDLK_M));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_M, false, ','));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_COMMA, false, ';'));
    CHECK(next(WM_KEYDOWN, 'M', SDL_SCANCODE_SEMICOLON));
    CHECK(next(WM_KEYDOWN, VK_OEM_COMMA, SDL_SCANCODE_M));
    CHECK(next(WM_KEYDOWN, VK_OEM_1, SDL_SCANCODE_COMMA));
    CHECK(GetKeyState('M') < 0 && GetKeyState(VK_OEM_COMMA) < 0 && GetKeyState(VK_OEM_1) < 0);
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_M, true, SDLK_M));
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_SEMICOLON, false, ';'));
    CHECK(next(WM_KEYDOWN, VK_OEM_COMMA, SDL_SCANCODE_M, true));
    CHECK(next(WM_KEYUP, 'M', SDL_SCANCODE_SEMICOLON));
    CHECK(GetAsyncKeyState('M') >= 0 && GetAsyncKeyState(VK_OEM_COMMA) < 0 && GetAsyncKeyState(VK_OEM_1) < 0);
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_COMMA, false, ','));
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_M, false, SDLK_M));
    CHECK(next(WM_KEYUP, VK_OEM_1, SDL_SCANCODE_COMMA) && next(WM_KEYUP, VK_OEM_COMMA, SDL_SCANCODE_M));
    CHECK(!GetKeyState('M') && !GetKeyState(VK_OEM_COMMA) && !GetKeyState(VK_OEM_1));

    // TranslateMessage's fallback for synthetic input also sees the logical key.
    character = 0;
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_M, false, ',') && event(SDL_EVENT_KEY_UP, SDL_SCANCODE_M));
    dispatch();
    CHECK(character == ',');

    hotkey = 0;
    CHECK(RegisterHotKey(top, 19, MOD_CONTROL | MOD_SHIFT, VK_OEM_COMMA));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LCTRL) && event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LSHIFT));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_M, false, ',', SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT));
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_LSHIFT) && event(SDL_EVENT_KEY_UP, SDL_SCANCODE_LCTRL));
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_M));
    dispatch();
    CHECK(hotkey == 19 && UnregisterHotKey(top, 19));
    CHECK(!GetKeyState(VK_CONTROL) && !GetKeyState(VK_SHIFT) && GetAsyncKeyState(VK_OEM_COMMA) >= 0);

    // If two layouts map different positions to Z, only the final key-up
    // releases the command. Focus loss must discard the physical mapping.
    modifier = 'Z';
    presses = releases = 0;
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, false, SDLK_Z));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Z, false, SDLK_Z));
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_Y));
    dispatch();
    CHECK(presses == 1 && !releases && GetKeyState('Z') < 0 && character == 'z');
    CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_Z));
    dispatch();
    CHECK(releases == 1 && !GetKeyState('Z'));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, false, SDLK_Z));
    CHECK(event(SDL_EVENT_WINDOW_FOCUS_LOST) && event(SDL_EVENT_WINDOW_FOCUS_GAINED));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y, true, SDLK_Y) && event(SDL_EVENT_KEY_UP, SDL_SCANCODE_Y));
    dispatch();
    CHECK(presses == 2 && releases == 2 && !GetKeyState('Z') && !GetKeyState('Y'));
    CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_Y) && event(SDL_EVENT_KEY_UP, SDL_SCANCODE_Y));
    dispatch();
    CHECK(character == 'y' && presses == 2 && releases == 2);
    modifier = 0;
    return 0;
}
// Read only a private render target. The lobby must also work before
// DirectDraw presents the first game frame.
bool test_panel()
{
    using namespace ra2::window;
    auto& d = desktop();
    auto* r = d.renderer;
    constexpr int w = 800, h = 600;
    constexpr Uint16 red = 0xf800, green = 0x07e0, blue = 0x001f;
    constexpr Uint32 r8 = 0xff0000, g8 = 0x00ff00, b8 = 0x0000ff;
    std::vector<Uint16> map(w*h, green), lobby(w*h, red), side(176*h, blue);
    auto frame = [&](Uint32 left, Uint32 middle, Uint32 right) {
        auto* target = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
        if (!target) return false;
        auto* old = SDL_GetRenderTarget(r);
        auto* image = SDL_SetRenderTarget(r, target) && render_frame()
                        ? SDL_RenderReadPixels(r, nullptr) : nullptr;
        auto pixel = [&](int x, Uint32 expected) {
            Uint8 red = 0, green = 0, blue = 0;
            if (!image || !SDL_ReadSurfacePixel(image, x, h/2, &red, &green, &blue, nullptr)) return false;
            const auto value = Uint32(red << 16 | green << 8 | blue);
            if (value != expected)
                std::fprintf(stderr, "panel x=%d: got %06x, expected %06x\n", x, value, expected);
            return value == expected;
        };
        const bool ok = pixel(623, left) && pixel(624, middle) && pixel(799, right);
        if (image) SDL_DestroySurface(image);
        if (!SDL_SetRenderTarget(r, old)) return false;
        SDL_DestroyTexture(target);
        return ok;
    };
    if (!r || d.texture || !set_panel(lobby.data(), w, h)) return false;
    const bool before_first_map = frame(r8, r8, r8);
    auto captured = [&](Uint16 left, Uint16 middle, Uint16 right) {
        std::vector<unsigned short> pixels;
        int width, height;
        auto* target = SDL_GetRenderTarget(r);
        const auto shown = presentations();
        return capture_frame(pixels, width, height) && width == w && height == h &&
               pixels[h/2*w + 623] == left && pixels[h/2*w + 624] == middle &&
               pixels[h/2*w + 799] == right && SDL_GetRenderTarget(r) == target &&
               shown == presentations();
    };
    if (!captured(red, red, red)) return false;
    d.texture = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!d.texture || !SDL_UpdateTexture(d.texture, nullptr, map.data(), w * 2)) return false;
    if (!set_panel(side.data(), 176, h) || !frame(g8, b8, b8) || !captured(green, blue, blue)) return false;
    if (!set_panel(lobby.data(), w, h) || !frame(r8, r8, r8)) return false;
    // Resume a paused map with no fresh game frame to undo the menu.
    if (!set_panel(side.data(), 176, h) || !frame(g8, b8, b8) || !captured(green, blue, blue)) return false;
    if (!set_panel(side.data(), 80, h) || !frame(g8, g8, b8)) return false;
    if (set_panel(side.data(), -1, h) || !frame(g8, g8, b8)) return false;
    std::fill(side.begin(), side.end(), red);
    if (!frame(g8, g8, r8) || !captured(green, green, red)) return false;
    if (!set_panel(nullptr) || !frame(g8, g8, g8)) return false;
    // A one-pixel stroke between two background pixels must remain
    // visible when SDL shrinks the game to fit a smaller window.
    auto* small = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w/2, h/2);
    if (!small) return false;
    auto* old = SDL_GetRenderTarget(r);
    for (int i = 0; i < w*h; i += 2) map[i] = red;
    if (!SDL_UpdateTexture(d.texture, nullptr, map.data(), w * 2)) return false;
    auto* image = SDL_SetRenderTarget(r, small) && render_frame() ? SDL_RenderReadPixels(r, nullptr) : nullptr;
    Uint8 rSmall = 0, gSmall = 0, bSmall = 0;
    const bool mixed = image && SDL_ReadSurfacePixel(image, w/4, h/4, &rSmall, &gSmall, &bSmall, nullptr)
                       && rSmall > 40 && gSmall > 40 && bSmall == 0;
    if (!mixed) {
        SDL_ScaleMode sampling = SDL_SCALEMODE_NEAREST;
        SDL_GetTextureScaleMode(d.texture, &sampling);
        std::fprintf(stderr,"downscale %d x %d, mode %d, pixel %d %d %d, %s\n",
                     small->w, small->h, int(sampling), rSmall, gSmall, bSmall, SDL_GetError());
    }
    if (image) SDL_DestroySurface(image);
    if (!SDL_SetRenderTarget(r, old)) return false;
    SDL_DestroyTexture(small);
    SDL_ScaleMode mode;
    return before_first_map && mixed && frame(g8, r8, g8) &&
           SDL_GetTextureScaleMode(d.texture, &mode) && mode == SDL_SCALEMODE_NEAREST;
}
} // namespace

int main()
{
    struct Cleanup { ~Cleanup() { ra2::window::shutdown(); } } done;
    WNDCLASSA wc{};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = "ra2-test";
    wc.hInstance = GetModuleHandleA(nullptr);
    CHECK(RegisterClassA(&wc));
    CHECK(!RegisterClassA(&wc) && GetLastError() == ERROR_CLASS_ALREADY_EXISTS);
    WNDCLASSA dbl = wc;
    dbl.lpszClassName = "ra2-test-double";
    dbl.style |= CS_DBLCLKS;
    CHECK(RegisterClassA(&dbl));
    for (auto message : {SDL_EVENT_WINDOW_CLOSE_REQUESTED, SDL_EVENT_QUIT}) {
        const bool double_clicks = message == SDL_EVENT_QUIT;
        const char* name = double_clicks ? dbl.lpszClassName : wc.lpszClassName;
        auto top = CreateWindowExA(0, name, "controls", WS_VISIBLE,
                                   0, 0, 800, 600, nullptr, nullptr, wc.hInstance, nullptr);
        CHECK(top && created == destroyed + 1 &&
              FindWindowA(double_clicks ? "RA2-test-double" : "RA2-test", "Controls") == top);
        dispatch();
        CHECK(GetSystemMetrics(SM_CXDRAG) == 4 && GetSystemMetrics(SM_CYDRAG) == 4);
        CHECK(test_clicks(top, double_clicks) == 0);
        CHECK(test_panel());
        CHECK(InvalidateRect(top, nullptr, FALSE) && GetUpdateRect(top, nullptr, FALSE));
        CHECK(UpdateWindow(top) && !GetUpdateRect(top, nullptr, FALSE));
        auto child = CreateWindowExA(0, "Button", "switch", WS_VISIBLE | WS_CHILD | WS_DISABLED,
                                     12, 20, 50, 30, top, HMENU(77), wc.hInstance, nullptr);
        CHECK(child && !IsWindowEnabled(child));
        POINT pt{1, 2};
        CHECK(ClientToScreen(child, &pt) && pt.x == 13 && pt.y == 22);
        CHECK(WindowFromPoint(pt) == top);
        CHECK(EnableWindow(child, TRUE) && WindowFromPoint(pt) == child);
        CHECK(ScreenToClient(child, &pt) && pt.x == 1 && pt.y == 2);
        CHECK(CheckDlgButton(top, 77, BST_CHECKED) && IsDlgButtonChecked(top, 77) == BST_CHECKED);
        CHECK(SetDlgItemTextA(top, 77, "updated"));
        char text[8]{};
        CHECK(GetWindowTextA(child, text, 4) == 3 && !std::strcmp(text, "upd"));
        CHECK(!SetCapture(child) && GetCapture() == child);
        CHECK(DestroyWindow(child) && !GetCapture() && !GetDlgItem(top, 77));

        auto dlg = CreateDialogParamA(wc.hInstance, MAKEINTRESOURCEA(226), top, dialog, 0);
        auto button = GetDlgItem(dlg, 1006);
        CHECK(button && GetParent(button) == dlg);
        SetFocus(button);
        MSG enter{};
        enter.hwnd = button;
        enter.message = WM_KEYDOWN;
        enter.wParam = VK_RETURN;
        dialog_command = 0;
        CHECK(IsDialogMessageA(dlg, &enter) && dialog_command == 1006);
        CHECK(DestroyWindow(dlg));
        SetFocus(top);

        // Press and release Shift in a single SDL batch. Windows reports
        // the state at each message, even when the key is already up.
        shifted = false;
        character = 0;
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_LSHIFT));
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_A));
        CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_A));
        CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_LSHIFT));
        dispatch();
        CHECK(shifted && character == 'A' && !GetKeyState(VK_SHIFT));
        CHECK((GetAsyncKeyState('A') & 1) && !GetAsyncKeyState('A'));
        CHECK(test_input() == 0);
        CHECK(test_layout(top) == 0);
        CHECK(RegisterHotKey(top, 17, 0, VK_F3));
        hotkey = 0;
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F3));
        CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_F3));
        dispatch();
        CHECK(hotkey == 17);
        CHECK(!RegisterHotKey(top, 18, 0x4000, VK_F3));
        CHECK(!UnregisterHotKey(top, 18) && UnregisterHotKey(top, 17) && !UnregisterHotKey(top, 17));
        CHECK(RegisterHotKey(top, 18, 0x4000, VK_F3)); // MOD_NOREPEAT
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F3));
        dispatch();
        CHECK(hotkey == 18);
        hotkey = 0;
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_F3, true));
        CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_F3));
        dispatch();
        CHECK(!hotkey && UnregisterHotKey(top, 18));
        ticks = 0;
        auto& timers = ra2::window::desktop().timers;
        const auto initial_timers = timers.size();
        CHECK(SetTimer(top, 21, 1, on_timer) == 21 && timers.back().interval == 10);
        // A filtered poll during a slow repaint must not queue multiple
        // callbacks in front of the user's next keystroke.
        MSG timer{};
        for (int i = 0; i < 3; ++i) {
            timers.back().deadline = 0;
            CHECK(!PeekMessageA(&timer, top, WM_CHAR, WM_CHAR, PM_REMOVE));
        }
        CHECK(event(SDL_EVENT_KEY_DOWN, SDL_SCANCODE_B));
        CHECK(event(SDL_EVENT_KEY_UP, SDL_SCANCODE_B));
        CHECK(PeekMessageA(&timer, nullptr, 0, 0, PM_REMOVE) && timer.message == WM_KEYDOWN);
        CHECK(PeekMessageA(&timer, nullptr, 0, 0, PM_REMOVE) && timer.message == WM_KEYUP);
        CHECK(PeekMessageA(&timer, top, WM_TIMER, WM_TIMER, PM_NOREMOVE) && timer.wParam == 21);
        CHECK(PeekMessageA(&timer, top, WM_TIMER, WM_TIMER, PM_REMOVE) && timer.wParam == 21);
        DispatchMessageA(&timer);
        CHECK(!PeekMessageA(&timer, top, WM_TIMER, WM_TIMER, PM_REMOVE));
        dispatch();
        CHECK(ticks == 1 && !KillTimer(top, 21));
        // OwnerDraw starts its scrollbar repeat at 500 ms, then resets
        // the same window timer to 25 ms while the mouse stays down.
        CHECK(SetTimer(top, 0, 500, nullptr) && timers.back().interval == 500);
        CHECK(SetTimer(top, 0, 25, nullptr) && timers.back().interval == 25);
        CHECK(timers.size() == initial_timers + 1);
        timers.back().deadline = 0;
        CHECK(PeekMessageA(&timer, top, WM_TIMER, WM_TIMER, PM_REMOVE));
        CHECK(timer.hwnd == top && timer.wParam == 0 && KillTimer(top, 0));
        CHECK(timers.size() == initial_timers);
        CHECK(SetTimer(top, 1, 0xffffffffU, nullptr) && timers.back().interval == 0x7fffffffU);
        CHECK(KillTimer(top, 1));
        CHECK(event(message));
        dispatch();
        CHECK(destroyed == created && !FindWindowA(name, nullptr));
    }
    PostQuitMessage(9);
    MSG msg;
    CHECK(PeekMessageA(&msg, nullptr, WM_KEYDOWN, WM_KEYUP, PM_REMOVE));
    CHECK(msg.message == WM_QUIT && msg.wParam == 9);
    return 0;
}
