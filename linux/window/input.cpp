// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "resource_ids.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
// Use a reserved key flag internally to distinguish printable keys whose
// layout and IME translation is delivered separately by SDL.
constexpr LPARAM has_text_input = 0x02000000;
constexpr UINT hotkey_no_repeat = 0x4000; // MOD_NOREPEAT is newer than the engine's Win32 headers.
struct Key { SDL_Scancode scan; int vk; char plain = 0, shift = 0; };
constexpr Key specials[] = {
    {SDL_SCANCODE_SPACE, VK_SPACE, ' ', ' '}, {SDL_SCANCODE_RETURN, VK_RETURN, 13, 13},
    {SDL_SCANCODE_KP_ENTER, VK_RETURN, 13, 13}, {SDL_SCANCODE_BACKSPACE, VK_BACK, 8, 8},
    {SDL_SCANCODE_ESCAPE, VK_ESCAPE, 27, 27}, {SDL_SCANCODE_TAB, VK_TAB, 9, 9},
    {SDL_SCANCODE_LSHIFT, VK_SHIFT}, {SDL_SCANCODE_RSHIFT, VK_SHIFT},
    {SDL_SCANCODE_LCTRL, VK_CONTROL}, {SDL_SCANCODE_RCTRL, VK_CONTROL},
    {SDL_SCANCODE_LALT, VK_MENU}, {SDL_SCANCODE_RALT, VK_MENU},
    {SDL_SCANCODE_LEFT, VK_LEFT}, {SDL_SCANCODE_RIGHT, VK_RIGHT},
    {SDL_SCANCODE_DOWN, VK_DOWN}, {SDL_SCANCODE_UP, VK_UP},
    {SDL_SCANCODE_INSERT, VK_INSERT}, {SDL_SCANCODE_DELETE, VK_DELETE},
    {SDL_SCANCODE_HOME, VK_HOME}, {SDL_SCANCODE_END, VK_END},
    {SDL_SCANCODE_PAGEUP, VK_PRIOR}, {SDL_SCANCODE_PAGEDOWN, VK_NEXT},
    {SDL_SCANCODE_PRINTSCREEN, VK_SNAPSHOT}, {SDL_SCANCODE_PAUSE, VK_PAUSE},
    {SDL_SCANCODE_CAPSLOCK, VK_CAPITAL}, {SDL_SCANCODE_SCROLLLOCK, VK_SCROLL},
    {SDL_SCANCODE_NUMLOCKCLEAR, VK_NUMLOCK}, {SDL_SCANCODE_KP_0, VK_NUMPAD0, '0', '0'},
    {SDL_SCANCODE_KP_PLUS, VK_ADD, '+', '+'}, {SDL_SCANCODE_KP_MINUS, VK_SUBTRACT, '-', '-'},
    {SDL_SCANCODE_KP_PERIOD, VK_DECIMAL, '.', '.'}, {SDL_SCANCODE_KP_MULTIPLY, VK_MULTIPLY, '*', '*'},
    {SDL_SCANCODE_KP_DIVIDE, VK_DIVIDE, '/', '?'}, {SDL_SCANCODE_0, '0', '0', ')'},
    {SDL_SCANCODE_MINUS, VK_OEM_MINUS, '-', '_'}, {SDL_SCANCODE_EQUALS, VK_OEM_PLUS, '=', '+'},
    {SDL_SCANCODE_COMMA, VK_OEM_COMMA, ',', '<'}, {SDL_SCANCODE_PERIOD, VK_OEM_PERIOD, '.', '>'},
    {SDL_SCANCODE_SEMICOLON, VK_OEM_1, ';', ':'}, {SDL_SCANCODE_SLASH, VK_OEM_2, '/', '?'},
    {SDL_SCANCODE_GRAVE, VK_OEM_3, 96, '~'}, {SDL_SCANCODE_LEFTBRACKET, VK_OEM_4, '[', '{'},
    {SDL_SCANCODE_BACKSLASH, VK_OEM_5, 92, '|'}, {SDL_SCANCODE_RIGHTBRACKET, VK_OEM_6, ']', '}'},
    {SDL_SCANCODE_APOSTROPHE, VK_OEM_7, 39, '"'}
};

Key key(unsigned scan)
{
    const auto code = static_cast<SDL_Scancode>(scan);
    if (scan >= SDL_SCANCODE_A && scan <= SDL_SCANCODE_Z) {
        int index = scan - SDL_SCANCODE_A;
        return {code, 'A' + index, char('a' + index), char('A' + index)};
    }
    if (scan >= SDL_SCANCODE_1 && scan <= SDL_SCANCODE_9) {
        int index = scan - SDL_SCANCODE_1;
        return {code, '1' + index, char('1' + index), "!@#$%^&*("[index]};
    }
    if (scan >= SDL_SCANCODE_KP_1 && scan <= SDL_SCANCODE_KP_9) {
        int index = scan - SDL_SCANCODE_KP_1;
        return {code, VK_NUMPAD1 + index, char('1' + index), char('1' + index)};
    }
    if (scan >= SDL_SCANCODE_F1 && scan <= SDL_SCANCODE_F12)
        return {code, VK_F1 + int(scan - SDL_SCANCODE_F1)};
    for (auto k : specials) if (k.scan == code) return k;
    return {SDL_SCANCODE_UNKNOWN, 0};
}

// WWKeyboardClass::To_ASCII passes the packed game key to both Win32
// functions. Strip only WWKEY_SHIFT_BIT so Ctrl/Alt shortcuts stay non-text.
constexpr unsigned ww_shift_bit = 0x100;
Key virtual_key(unsigned vk)
{
    vk &= ~ww_shift_bit;
    if (vk)
        for (unsigned i = 4; i <= SDL_SCANCODE_RGUI; ++i) {
            const auto k = key(i);
            if (unsigned(k.vk) == vk) return k;
        }
    return {SDL_SCANCODE_UNKNOWN, 0};
}

void set_key(int vk, bool down)
{
    auto& state = ra2::window::desktop().keys[vk];
    if (down) state.store(SHORT(0x8001));
    else state.fetch_and(1);
}

// WWKeyboardClass uses one virtual key for both sides. Keep the physical
// keys in the same array cleared on focus loss and display teardown.
bool modifier_transition(const SDL_KeyboardEvent& event, bool down)
{
    auto change = [&](int side, int other) {
        const auto& keys = ra2::window::desktop().keys;
        if ((down && event.repeat) || (keys[side] < 0) == down) return false;
        set_key(side, down);
        return keys[other] >= 0;
    };
    switch (event.scancode) {
    case SDL_SCANCODE_LSHIFT: return change(VK_LSHIFT, VK_RSHIFT);
    case SDL_SCANCODE_RSHIFT: return change(VK_RSHIFT, VK_LSHIFT);
    case SDL_SCANCODE_LCTRL: return change(VK_LCONTROL, VK_RCONTROL);
    case SDL_SCANCODE_RCTRL: return change(VK_RCONTROL, VK_LCONTROL);
    case SDL_SCANCODE_LALT: return change(VK_LMENU, VK_RMENU);
    case SDL_SCANCODE_RALT: return change(VK_RMENU, VK_LMENU);
    default: return true;
    }
}

// SDL's keycode follows the layout, whereas its scancode is the physical
// location. Keep the latter in lParam and leave committed text to the IME.
// Non-ASCII keycodes and scan-only events retain their physical fallback.
int layout_vk(const SDL_KeyboardEvent& event, int fallback)
{
    if (event.mod & (SDL_KMOD_MODE | SDL_KMOD_RALT)) return fallback;
    const auto code = event.key;
    if (code >= 'a' && code <= 'z') return 'A' + int(code - 'a');
    if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) return int(code);

    // AZERTY moves M, comma and semicolon together. Use the main keyboard's
    // punctuation, never keypad operators. Keep the number row available for
    // control groups even where its unshifted legends include ' or -.
    if (code < 32 || code > 126 ||
        (event.scancode >= SDL_SCANCODE_1 && event.scancode <= SDL_SCANCODE_0)) return fallback;
    const char plain = code == '+' ? '=' : char(code);
    for (const auto& k : specials)
        if (k.scan >= SDL_SCANCODE_MINUS && k.scan <= SDL_SCANCODE_SLASH && k.plain == plain)
            return k.vk;
    return fallback;
}

// Switching layouts or NumLock while holding a key must not redirect its
// repeat or release. Multiple physical keys can hold the same VK.
bool key_transition(Key& k, const SDL_KeyboardEvent& event, bool down)
{
    const bool printable = (k.scan >= SDL_SCANCODE_A && k.scan <= SDL_SCANCODE_0) ||
                           (k.scan >= SDL_SCANCODE_MINUS && k.scan <= SDL_SCANCODE_SLASH);
    const bool pad = k.scan >= SDL_SCANCODE_KP_1 && k.scan <= SDL_SCANCODE_KP_PERIOD;
    if (!printable && !pad && (k.scan < SDL_SCANCODE_INSERT || k.scan > SDL_SCANCODE_UP)) return true;
    auto& keys = ra2::window::desktop().key_by_scan;
    auto& held = keys[k.scan];
    if (held) {
        if (down && !event.repeat) return false;
        if (printable) k.vk = held; // Retain k.plain to suppress duplicate text on repeats.
        else if (held != k.vk) k = {k.scan, held};
        if (down) return true;
        held = 0;
    } else {
        if (!down || event.repeat) return false;
        if (printable) k.vk = layout_vk(event, k.vk);
        else if (pad && !(event.mod & SDL_KMOD_NUM)) {
            // SDL orders these as 1 through 9, 0 and decimal point.
            constexpr int nav[] = {VK_END, VK_DOWN, VK_NEXT, VK_LEFT, VK_CLEAR, VK_RIGHT,
                                   VK_HOME, VK_UP, VK_PRIOR, VK_INSERT, VK_DELETE};
            k = {k.scan, nav[k.scan - SDL_SCANCODE_KP_1]};
        }
    }
    const bool shared = std::find(keys.begin(), keys.end(), k.vk) != keys.end();
    if (down) held = BYTE(k.vk);
    return !shared;
}

unsigned mouse_mods()
{
    const auto& keys = ra2::window::desktop().keys;
    return (keys[VK_LBUTTON] < 0 ? MK_LBUTTON : 0) |
           (keys[VK_RBUTTON] < 0 ? MK_RBUTTON : 0) |
           (keys[VK_MBUTTON] < 0 ? MK_MBUTTON : 0) |
           (keys[VK_SHIFT] < 0 ? MK_SHIFT : 0) |
           (keys[VK_CONTROL] < 0 ? MK_CONTROL : 0);
}

// GetKeyState follows the last message removed from the queue. SDL can
// deliver an entire key chord, including releases, in one pump().
void remove_input(const MSG& msg)
{
    auto& keys = ra2::window::desktop().message_keys;
    switch (msg.message) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
    case WM_KEYUP: case WM_SYSKEYUP:
        if (msg.wParam < keys.size()) {
            auto& state = keys[msg.wParam];
            bool down = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN;
            int toggle = state & 1;
            if (down && state >= 0 && (msg.wParam == VK_CAPITAL || msg.wParam == VK_NUMLOCK ||
                                      msg.wParam == VK_SCROLL)) toggle ^= 1;
            state = SHORT((down ? 0x8000 : 0) | toggle);
        }
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_LBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: case WM_MBUTTONUP:
        keys[VK_LBUTTON] = msg.wParam & MK_LBUTTON ? SHORT(0x8000) : 0;
        keys[VK_RBUTTON] = msg.wParam & MK_RBUTTON ? SHORT(0x8000) : 0;
        keys[VK_MBUTTON] = msg.wParam & MK_MBUTTON ? SHORT(0x8000) : 0;
        break;
    case WM_ACTIVATEAPP:
        if (!msg.wParam) for (auto& k : keys) k.fetch_and(1);
        break;
    }
}
} // namespace

namespace ra2::window {
bool game_key_held(unsigned vk)
{
    const auto& held = desktop().game_keys;
    return vk < held.size() && held[vk];
}

static void enqueue(HWND h, UINT message, WPARAM w, LPARAM l, bool input = false, bool first = false,
                    bool update = false, std::string text = {}, int marked = 0)
{
    auto& d = desktop();
    MSG msg{h, message, w, l, GetTickCount(), {d.x.load(), d.y.load()}};
    const std::lock_guard lock(d.queue_mutex);
    if (first) d.queue.push_front({msg, input, update, std::move(text), marked});
    else if (input && message == WM_MOUSEMOVE && !d.queue.empty() &&
             d.queue.back().input && d.queue.back().msg.message == message)
        d.queue.back().msg = msg;
    else d.queue.push_back({msg, input, update, std::move(text), marked});
}

void queue(HWND h, UINT message, WPARAM w, LPARAM l)
{
    enqueue(h, message, w, l, false, false, message == WM_PAINT);
}

// The engine's ComboDropWin takes mouse capture, but the old focus (often
// a slider) still receives keyboard messages. Consume both halves of a key
// and keep repeats of Enter/Esc from activating the newly uncovered dialog.
bool combo_popup_key(const MSG& msg, bool dispatch)
{
    const bool up = msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP;
    if (!up && msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    constexpr WPARAM keys[] = {VK_ESCAPE, VK_RETURN, VK_UP, VK_DOWN, VK_HOME, VK_END, VK_PRIOR, VK_NEXT};
    const auto key = std::find(std::begin(keys), std::end(keys), msg.wParam);
    if (key == std::end(keys)) return false;
    const BYTE bit = 1u << (key - keys);
    auto& held = desktop().popup_keys;
    if (up) {
        const bool consumed = held & bit;
        if (dispatch) held &= ~bit;
        return consumed;
    }
    const bool repeat = (msg.lParam & (1u << 30)) && (held & bit);
    if (repeat && (msg.wParam == VK_ESCAPE || msg.wParam == VK_RETURN)) return true;
    auto drop = find(GetCapture());
    if (!drop || !drop->combo_popup()) return repeat;
    if (dispatch) {
        held |= bit;
        SendMessageA(drop->handle, WM_KEYDOWN, msg.wParam, msg.lParam);
    }
    return true;
}

void forget_messages(HWND h)
{
    auto& d = desktop();
    const std::lock_guard lock(d.queue_mutex);
    d.queue.erase(std::remove_if(d.queue.begin(), d.queue.end(),
                                [h](auto& m) { return m.msg.hwnd == h; }), d.queue.end());
}

// The key that committed a composition still belongs to the message line
// until released, even when a dialog takes focus before the next repeat.
static bool held_for_text(const MSG& msg)
{
    const auto& swallowed = desktop().game_text.swallowed;
    if (msg.wParam >= swallowed.size() || !swallowed[msg.wParam]) return false;
    return msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP ||
           ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) && (msg.lParam & 0x40000000));
}

static void route(MSG& msg)
{
    auto& d = desktop();
    if (msg.message == WM_IME_COMPOSITION) {
        auto field = find(GetFocus());
        const bool edit = field && field->enabled && field->visible &&
            (field->owner_edit || (field->native() && field->kind == Kind::edit));
        if (edit && !((field->owner_edit ? field->edit_style : field->style) & ES_READONLY) &&
            d.sdl && SDL_TextInputActive(d.sdl)) msg.hwnd = field->handle;
        else msg.hwnd = d.game_text.active ? d.top.load() : nullptr;
    } else if (msg.message == unicode_message || (msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST)) {
        msg.hwnd = GetFocus();
        if (!msg.hwnd) msg.hwnd = d.top;
        if (d.modal && !within(d.modal, msg.hwnd)) msg.hwnd = d.modal;
        if (msg.message == unicode_message || (msg.lParam & has_text_input)) {
            auto field = find(msg.hwnd);
            const bool edit = field && field->enabled && field->visible &&
                (field->owner_edit || (field->native() && field->kind == Kind::edit));
            const bool game = d.game_text.active && msg.hwnd == d.top;
            if (msg.message == unicode_message) {
                if (!edit && !game) msg.hwnd = nullptr;
            } else if ((!edit && !game) || !d.sdl || !SDL_TextInputActive(d.sdl)) {
                msg.lParam &= ~has_text_input;
            }
        }
        if (held_for_text(msg) || ((msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP) &&
            msg.wParam < d.game_keys.size() && d.game_keys[msg.wParam])) msg.hwnd = d.top;
    } else {
        msg.hwnd = GetCapture();
        if (!msg.hwnd && ((msg.message == WM_LBUTTONUP && d.game_keys[VK_LBUTTON]) ||
                          (msg.message == WM_RBUTTONUP && d.game_keys[VK_RBUTTON]) ||
                          (msg.message == WM_MBUTTONUP && d.game_keys[VK_MBUTTON]))) msg.hwnd = d.top;
        if (!msg.hwnd) msg.hwnd = WindowFromPoint(msg.pt);
        if (!msg.hwnd && !d.modal) msg.hwnd = d.top;
        // SDL counts clicks on the whole display. After capture and hit
        // testing, keep the second press for a game window whose class did
        // not request double-clicks. Controls have their own click handling.
        if (msg.hwnd == d.top && (msg.message == WM_LBUTTONDBLCLK ||
            msg.message == WM_RBUTTONDBLCLK || msg.message == WM_MBUTTONDBLCLK)) {
            if (auto window = find(msg.hwnd); window && window->kind == Kind::window) {
                const auto cls = d.classes.find(window->name);
                if (cls != d.classes.end() && !(cls->second.style & CS_DBLCLKS)) msg.message -= 2;
            }
        }
        POINT point = msg.pt;
        if (msg.message != WM_MOUSEWHEEL) {
            ScreenToClient(msg.hwnd, &point);
            // The engine reads mouse positions as unsigned words. Captured
            // child controls still need signed coordinates for drag-out.
            if (msg.hwnd == d.top) {
                point.x = std::clamp<LONG>(point.x, 0, d.width - 1);
                point.y = std::clamp<LONG>(point.y, 0, d.height - 1);
            }
        }
        msg.lParam = MAKELPARAM(point.x, point.y);
    }
}

static HWND close_target()
{
    auto& d = desktop();
    if (d.modal) return d.modal;
    // WS_Create_Dialog uses a modeless child on the game's only SDL window.
    for (HWND h = GetFocus() ? GetFocus() : GetActiveWindow(); h; h = GetParent(h)) {
        auto w = find(h);
        if (w && w->kind == Kind::dialog) {
            if (w->cancel_button && IsWindowVisible(h) && IsWindowEnabled(h)) return h;
            break;
        }
    }
    return d.top;
}

// When a window is smaller than the game, the last pixel can map to
// e.g. 798 instead of 799. Scroll_Edge needs the exact game boundary.
// Keep bars and captured drags outside the image at their original points.
static POINT game_point(SDL_FPoint raw, float x, float y)
{
    auto& d = desktop();
    POINT p{int(std::floor(x)), int(std::floor(y))};
    if (x < 0 || y < 0 || x >= d.width || y >= d.height) return p;
    float next_x, next_y;
    if (from_window(raw.x + (x < d.width / 2 ? -1 : 1),
                    raw.y + (y < d.height / 2 ? -1 : 1), &next_x, &next_y)) {
        if (next_x < 0) p.x = 0;
        if (next_x >= d.width) p.x = d.width - 1;
        if (next_y < 0) p.y = 0;
        if (next_y >= d.height) p.y = d.height - 1;
    }
    return p;
}

// The sidebar and list controls act once per WM_MOUSEWHEEL, using only
// the sign. A high-resolution wheel can send fractions or several notches.
static void scroll_wheel(HWND top, SDL_MouseID source, double delta)
{
    auto& d = desktop();
    auto& wheel = d.wheel;
    HWND target = GetCapture();
    if (!target) target = WindowFromPoint({d.x.load(), d.y.load()});
    if (!target) target = top;
    if (wheel.target != target || wheel.source != source) wheel = {target, source, 0};
    double total = wheel.fraction + delta;
    // SDL supplies floats. Ten events of 0.1 should leave no remainder.
    const double nearest = std::round(total);
    if (std::abs(total - nearest) < 1e-6) total = nearest;
    double steps;
    wheel.fraction = std::modf(total, &steps);
    const auto mods = MAKEWPARAM(mouse_mods(), steps < 0 ? -WHEEL_DELTA : WHEEL_DELTA);
    // Bound a single event's contribution to the Windows queue.
    const int count = int(std::min(std::abs(steps), 256.0));
    for (int i = 0; i < count; ++i) enqueue(top, WM_MOUSEWHEEL, mods, 0, true);
}

#ifdef __APPLE__
static void (*motion_handler)() = nullptr;
void set_pointer_motion_handler(void (*handler)()) { motion_handler = handler; }
#endif

void pump()
{
    auto& d = desktop();
    if (!d.initialized || !SDL_IsMainThread()) return;
    update_mouse_grab();
    refresh_controls();
    const HWND top = d.top;
    const auto id = d.sdl ? SDL_GetWindowID(d.sdl) : 0;
    auto accepts = [&](SDL_WindowID source) {
        return top && d.input_active && (!source || source == id);
    };
    POINT origin{};
    ClientToScreen(top, &origin);
    SDL_Event e;
#ifdef __APPLE__
    bool moved = false;
#endif
    while (SDL_PollEvent(&e)) {
        if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST &&
            (!top || (e.window.windowID && e.window.windowID != id))) continue;
        switch (e.type) {
        // The engine pumps WM_QUIT but stops its view loop on WM_DESTROY.
        case SDL_EVENT_QUIT:
            if (top) queue(close_target(), WM_CLOSE, 0, 0);
            else PostQuitMessage(0);
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: queue(close_target(), WM_CLOSE, 0, 0); break;
        case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
            if (d.sdl && e.display.displayID == SDL_GetDisplayForWindow(d.sdl)) update_display_rate();
            break;
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
        case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
            update_display_rate();
            [[fallthrough]];
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            update_mouse_grab(true);
            refresh_text_area();
            // A resize need not generate motion. Reproject the stationary
            // pointer before the engine polls GetCursorPos for this frame.
            if (d.input_active && (d.has_pointer || d.mouse_held())) {
                float x, y;
                if (from_window(d.window_point.x, d.window_point.y, &x, &y)) {
                    d.has_pointer = x >= 0 && y >= 0 && x < d.width && y < d.height;
                    const auto pos = game_point(d.window_point, x, y);
                    if ((d.has_pointer || d.mouse_held()) &&
                        (d.x != pos.x + origin.x || d.y != pos.y + origin.y)) {
                        d.x = pos.x + origin.x;
                        d.y = pos.y + origin.y;
                        enqueue(top, WM_MOUSEMOVE, mouse_mods(), 0, true);
                    }
                }
            }
            [[fallthrough]];
        case SDL_EVENT_WINDOW_EXPOSED:
            center_if_no_pointer();
            repaint();
            InvalidateRect(top, nullptr, FALSE);
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            d.wheel = {};
            if (!d.mouse_held()) {
                d.has_pointer = false;
                center_if_no_pointer();
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST: {
            bool gained = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
            if (d.saw_focus && gained == d.input_active) break;
            d.saw_focus = true;
            d.input_active = gained;
            update_mouse_grab();
            // Keep the release at the last actual mouse position, before
            // resetting the cursor used by edge scrolling in the next frame.
            queue(top, WM_ACTIVATEAPP, gained, 0);
            if (!gained) {
                for (auto& k : d.keys) k.store(0);
                d.key_by_scan.fill(0);
                d.wheel = {};
                d.fullscreen_chord = false;
                d.has_pointer = false;
                center_if_no_pointer();
            }
            break;
        }
        case SDL_EVENT_TEXT_EDITING:
            // IMEs can queue a preview, a physical Enter and the final text
            // in one poll. Preserve their order and copy SDL's temporary text.
            if (accepts(e.edit.windowID))
                enqueue(top, WM_IME_COMPOSITION, WPARAM(e.edit.start), 0, true, false, false,
                        e.edit.text ? e.edit.text : "", e.edit.length);
            break;
        case SDL_EVENT_TEXT_INPUT: {
            if (!accepts(e.text.windowID)) break;
            if (!e.text.text) break;
            // A click or Tab in this same batch may change the edit that
            // receives the committed text. Route it with the key events.
            const char* text = e.text.text;
            if (auto ch = SDL_StepUTF8(&text, nullptr))
                enqueue(top, unicode_message, ch, 0, true, false, false, text);
            break;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            if (!accepts(e.key.windowID)) break;
            auto k = key(e.key.scancode);
            if (!k.vk) break;
            bool down = e.type == SDL_EVENT_KEY_DOWN;
            if (!modifier_transition(e.key, down) || !key_transition(k, e.key, down)) break;
            UINT mods = (e.key.mod & SDL_KMOD_SHIFT ? MOD_SHIFT : 0) |
                        (e.key.mod & SDL_KMOD_ALT ? MOD_ALT : 0) |
                        (e.key.mod & SDL_KMOD_CTRL ? MOD_CONTROL : 0) |
                        (e.key.mod & SDL_KMOD_GUI ? MOD_WIN : 0);
            if (k.vk == VK_RETURN && d.fullscreen_chord) {
                d.fullscreen_chord = down;
                break;
            }
            if (!down && d.keys[k.vk] >= 0) break;
            bool hot = false;
            if (down) for (auto hk : d.hotkeys) {
                if ((hk.modifiers & ~hotkey_no_repeat) == mods && hk.key == unsigned(k.vk)) {
                    if (!e.key.repeat || !(hk.modifiers & hotkey_no_repeat))
                        queue(hk.target, WM_HOTKEY, hk.id, MAKELPARAM(mods, k.vk));
                    hot = true;
                }
            }
            if (!hot && down && !e.key.repeat && k.vk == VK_RETURN && mods == MOD_ALT &&
                d.keys[VK_RETURN] >= 0) {
                bool full = SDL_GetWindowFlags(d.sdl) & SDL_WINDOW_FULLSCREEN;
                if (!SDL_SetWindowFullscreen(d.sdl, !full))
                    std::fprintf(stderr, "SDL fullscreen: %s\n", SDL_GetError());
                d.fullscreen_chord = true;
                break;
            }
            set_key(k.vk, down);
            if (hot) break;
            const bool alt = (mods & MOD_ALT) || k.vk == VK_MENU;
            UINT msg = down ? (alt ? WM_SYSKEYDOWN : WM_KEYDOWN) : (alt ? WM_SYSKEYUP : WM_KEYUP);
            LPARAM flags = (unsigned(k.scan) << 16) | 1 | (alt ? 0x20000000U : 0) |
                           (!down ? 0xc0000000U : e.key.repeat ? 0x40000000U : 0);
            if (down && e.key.windowID && k.plain >= 32 && !(mods & MOD_CONTROL) && d.keys[VK_CONTROL] >= 0)
                flags |= has_text_input;
            enqueue(top, msg, k.vk, flags, true);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL: {
            const bool motion = e.type == SDL_EVENT_MOUSE_MOTION;
            const bool wheel = e.type == SDL_EVENT_MOUSE_WHEEL;
            if (!accepts(motion ? e.motion.windowID : wheel ? e.wheel.windowID : e.button.windowID)) break;
            // Only the pointer position depends on render scaling.
            const double delta = wheel ? (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y) : 0;
            if (wheel && (!std::isfinite(delta) || delta == 0)) break;
            const SDL_FPoint point{motion ? e.motion.x : wheel ? e.wheel.mouse_x : e.button.x,
                                   motion ? e.motion.y : wheel ? e.wheel.mouse_y : e.button.y};
            float x, y;
            if (!from_window(point.x, point.y, &x, &y)) break;
            // Letterbox bars are outside the game, even by a fraction of a
            // pixel. Finish drags that started inside the game, though.
            const bool outside = x < 0 || y < 0 || x >= d.width || y >= d.height;
            if (outside && !d.mouse_held()) {
                d.wheel = {};
                d.has_pointer = false;
                center_if_no_pointer();
                break;
            }
            if (outside && (wheel || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)) break;
            UINT msg = WM_MOUSEMOVE;
            if (!motion && !wheel) {
                bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                int vk;
                switch (e.button.button) {
                case SDL_BUTTON_LEFT: msg = WM_LBUTTONDOWN; vk = VK_LBUTTON; break;
                case SDL_BUTTON_RIGHT: msg = WM_RBUTTONDOWN; vk = VK_RBUTTON; break;
                case SDL_BUTTON_MIDDLE: msg = WM_MBUTTONDOWN; vk = VK_MBUTTON; break;
                default: continue;
                }
                if (!down && d.keys[vk] >= 0) break;
                set_key(vk, down);
                if (!down) ++msg;
                else if (e.button.clicks == 2) msg += 2;
            }
            const auto pos = game_point(point, x, y);
            d.x = pos.x + origin.x;
            d.y = pos.y + origin.y;
            d.has_pointer = !outside;
#ifdef __APPLE__
            moved |= motion && !outside;
#endif
            d.window_point = point;
            if (wheel) scroll_wheel(top, e.wheel.which, delta);
            else enqueue(top, msg, mouse_mods(), 0, true);
            if (outside) center_if_no_pointer();
            break;
        }
        }
    }
#ifdef __APPLE__
    // Collapse a burst of mouse samples into one cursor repaint on the
    // window thread. The tactical loop already draws its own cursor.
    if (moved && d.input_active && motion_handler) motion_handler();
#endif
}
} // namespace ra2::window

using namespace ra2::window;
BOOL WINAPI PeekMessageA(MSG* msg, HWND h, UINT first, UINT last, UINT flags)
{
    if (!msg) return FALSE;
    pump();
    auto& d = desktop();
    const std::lock_guard lock(d.queue_mutex);
    for (auto i = d.queue.begin(); i != d.queue.end();) {
        MSG next = i->msg;
        if (i->input) route(next);
        const bool text = i->input && (next.message == unicode_message || next.message == WM_IME_COMPOSITION);
        // Once a commit has started, never send its tail to a new focus.
        if ((text && !next.hwnd) || (i->offset && next.hwnd != i->msg.hwnd) ||
            (i->update && !GetUpdateRect(next.hwnd, nullptr, FALSE))) {
            i = d.queue.erase(i);
            continue;
        }
        if (next.message != WM_QUIT && ((h && !within(h, next.hwnd)) ||
            ((first || last) && (next.message < first || next.message > last)))) { ++i; continue; }
        *msg = next;
        if (flags & PM_REMOVE) {
            bool more = false;
            if (text) {
                if (auto field = find(msg->hwnd)) {
                    if (msg->message == WM_IME_COMPOSITION) field->preedit = std::move(i->text);
                    else {
                        field->preedit.clear();
                        // Deliver one WM_UNICHAR at a time. A full edit still receives
                        // the rejected character for EN_MAXTEXT, but nothing after it
                        // from this SDL event. The chat line handles its own limits.
                        if (i->offset < i->text.size() &&
                            (msg->hwnd == d.top || edit_character_fits(*field, msg->wParam))) {
                            auto cursor = i->text.c_str() + i->offset;
                            i->msg.wParam = SDL_StepUTF8(&cursor, nullptr);
                            i->offset = cursor - i->text.c_str();
                            i->msg.hwnd = msg->hwnd;
                            more = true;
                        }
                    }
                    // SDL supplies character indices. The ANSI IME bridge and
                    // the two edit implementations use UTF-8 byte offsets.
                    const auto* start = field->preedit.c_str();
                    auto cursor = start;
                    int chars = msg->message == WM_IME_COMPOSITION ? int(msg->wParam) : 0;
                    if (chars < 0) cursor += field->preedit.size();
                    else while (*cursor && chars-- > 0) SDL_StepUTF8(&cursor, nullptr);
                    field->preedit_cursor = cursor - start;
                    for (int count = i->marked; *cursor && count > 0; --count) SDL_StepUTF8(&cursor, nullptr);
                    field->preedit_end = cursor - start;
                    if (msg->hwnd == d.top) d.game_text.cursor = int(field->preedit_cursor);
                }
                d.refresh = true;
            }
            remove_input(*msg);
            if (!more) d.queue.erase(i);
        }
        return TRUE;
    }
    // Generate a low-priority timer only when the requested messages
    // have been drained. Slow drawing or filtered polls must not leave
    // a backlog of callbacks ahead of pending keyboard and IME events.
    if (!d.initialized || !SDL_IsMainThread() ||
        ((first || last) && (WM_TIMER < first || WM_TIMER > last))) return FALSE;
    const auto now = SDL_GetTicks();
    Timer* due = nullptr;
    for (auto& timer : d.timers) {
        if (timer.deadline > now || (h && !within(h, timer.handle))) continue;
        if (!due || timer.deadline < due->deadline) due = &timer;
    }
    if (!due) return FALSE;
    due->deadline = now + due->interval;
    *msg = MSG{due->handle, WM_TIMER, due->id, reinterpret_cast<LPARAM>(due->proc),
               GetTickCount(), {d.x.load(), d.y.load()}};
    if (!(flags & PM_REMOVE)) d.queue.push_back({*msg, false, false});
    return TRUE;
}

BOOL WINAPI PostMessageA(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    // Explicit WM_PAINT posts (e.g. from mapgen.cpp) are independent of
    // the update region and must survive ValidateRect.
    enqueue(h, msg, w, l);
    return TRUE;
}

void WINAPI PostQuitMessage(int code) { queue(nullptr, WM_QUIT, code, 0); }

// WWKeyboardClass keeps its own key state. Only synthesize releases for
// presses that actually reached the game, never for dialog shortcuts.
static void track_game_input(const MSG& msg)
{
    auto& held = desktop().game_keys;
    switch (msg.message) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (msg.wParam < held.size()) held[msg.wParam] = msg.lParam | 1;
        break;
    case WM_KEYUP: case WM_SYSKEYUP:
        if (msg.wParam < held.size()) held[msg.wParam] = 0;
        break;
    case WM_LBUTTONDOWN: held[VK_LBUTTON] = 1; break;
    case WM_RBUTTONDOWN: held[VK_RBUTTON] = 1; break;
    case WM_MBUTTONDOWN: held[VK_MBUTTON] = 1; break;
    case WM_LBUTTONUP: held[VK_LBUTTON] = 0; break;
    case WM_RBUTTONUP: held[VK_RBUTTON] = 0; break;
    case WM_MBUTTONUP: held[VK_MBUTTON] = 0; break;
    }
}

static LRESULT activate_app(const MSG& msg)
{
    auto& d = desktop();
    const HWND top = msg.hwnd;
    if (!msg.wParam && !d.suspended) {
        d.suspended = true;
        d.popup_keys = 0;
        d.resume_focus = GetFocus();
        d.resume_active = GetActiveWindow();
        d.active = nullptr;
        // Process capture after earlier button-down messages have run.
        if (HWND capture = GetCapture()) {
            SendMessageA(capture, WM_CANCELMODE, 0, 0);
            if (GetCapture() == capture) ReleaseCapture();
        }
        SetFocus(nullptr);
        auto held = d.game_keys;
        d.game_keys.fill(0);
        d.game_text.swallowed.fill(false);
        POINT point = msg.pt;
        ScreenToClient(top, &point);
        for (unsigned vk = 0; vk < held.size(); ++vk) {
            if (!held[vk]) continue;
            if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON) {
                UINT up = vk == VK_LBUTTON ? WM_LBUTTONUP : vk == VK_RBUTTON ? WM_RBUTTONUP : WM_MBUTTONUP;
                SendMessageA(top, up, 0, MAKELPARAM(point.x, point.y));
            } else {
                UINT up = held[vk] & 0x20000000 ? WM_SYSKEYUP : WM_KEYUP;
                SendMessageA(top, up, vk, (held[vk] & 0x20ff0000u) | 0xc0000001u);
            }
        }
    } else if (msg.wParam && d.suspended) {
        d.suspended = false;
        auto usable = [&](HWND h) {
            return IsWindowEnabled(h) && IsWindowVisible(h) && (!d.modal || within(d.modal, h));
        };
        HWND active = usable(d.resume_active) ? d.resume_active : d.modal ? d.modal : top;
        HWND focus = d.resume_focus;
        d.resume_focus = d.resume_active = nullptr;
        SetActiveWindow(active);
        auto result = SendMessageA(top, WM_ACTIVATEAPP, TRUE, msg.lParam);
        // Focus_Restore may first select the containing modeless dialog.
        if (usable(focus)) SetFocus(focus);
        else if (!GetFocus()) SetFocus(GetActiveWindow());
        return result;
    }
    return SendMessageA(top, WM_ACTIVATEAPP, msg.wParam, msg.lParam);
}

static bool game_text_key(const MSG& msg)
{
    auto& d = desktop();
    if (msg.hwnd != d.top || (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN)) return false;
    if (held_for_text(msg)) return true;
    if (!d.game_text.active) return false;
    if (msg.lParam & has_text_input) return true;
    // Enter, Escape and arrows belong to the IME until composition ends.
    return composing(msg.hwnd) && msg.wParam != VK_MENU && msg.wParam != VK_SHIFT && msg.wParam != VK_CONTROL;
}

// SDL can deliver a physical editing key during an active composition.
// Neither edit implementation should apply it to the committed selection.
static bool preedit_key(const MSG& msg)
{
    if (msg.message != WM_KEYDOWN || msg.hwnd == desktop().top) return false;
    switch (msg.wParam) {
    case VK_BACK: case VK_DELETE: case VK_HOME: case VK_END: case VK_LEFT: case VK_RIGHT:
        return composing(msg.hwnd);
    default: return false;
    }
}

LRESULT WINAPI DispatchMessageA(const MSG* msg)
{
    if (!msg || preedit_key(*msg) || combo_popup_key(*msg)) return 0;
    if (msg->message == WM_IME_COMPOSITION && msg->hwnd != desktop().top) refresh_text_area();
    // The map picker's WS_Wait_Dialog dispatches keys directly, bypassing
    // the normal modeless dialog loop in Windows_Message_Handler.
    if (msg->message == WM_KEYDOWN &&
        (msg->wParam == VK_RETURN || msg->wParam == VK_ESCAPE || msg->wParam == VK_TAB)) {
        auto item = find(msg->hwnd);
        if (item && item->resource == IDD_MAPGEN_FS) {
            MSG key = *msg;
            if (IsDialogMessageA(item->kind == Kind::dialog ? item->handle : item->parent, &key)) return 0;
        }
    }
    if (msg->hwnd && msg->hwnd == desktop().top) {
        if (msg->message == WM_ACTIVATEAPP) return activate_app(*msg);
        auto& input = desktop().game_text;
        if (msg->wParam < input.swallowed.size()) {
            auto& swallowed = input.swallowed[msg->wParam];
            if (msg->message == WM_KEYDOWN || msg->message == WM_SYSKEYDOWN) {
                if (game_text_key(*msg)) {
                    swallowed = !desktop().game_keys[msg->wParam];
                    return 0;
                }
                swallowed = false;
            } else if ((msg->message == WM_KEYUP || msg->message == WM_SYSKEYUP) && swallowed) {
                swallowed = false;
                return 0;
            }
        }
        track_game_input(*msg);
    }
    if (msg->message == WM_TIMER && msg->lParam) {
        reinterpret_cast<TIMERPROC>(msg->lParam)(msg->hwnd, WM_TIMER, msg->wParam, msg->time);
        return 0;
    }
    if (msg->message == WM_MOUSEMOVE && !GetCapture()) {
        SendMessageA(msg->hwnd, WM_NCHITTEST, 0, MAKELPARAM(msg->pt.x, msg->pt.y));
        SendMessageA(msg->hwnd, WM_SETCURSOR, WPARAM(msg->hwnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    }
    return SendMessageA(msg->hwnd, msg->message, msg->wParam, msg->lParam);
}

BOOL WINAPI TranslateMessage(const MSG* msg)
{
    if (!msg || (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN)) return FALSE;
    if ((msg->lParam & has_text_input) || game_text_key(*msg) || preedit_key(*msg) ||
        combo_popup_key(*msg, false)) return TRUE;
    BYTE state[256]{};
    state[VK_SHIFT] = GetKeyState(VK_SHIFT) < 0 ? 0x80 : 0;
    state[VK_CAPITAL] = GetKeyState(VK_CAPITAL) & 1;
    WORD c = 0;
    if (ToAscii(msg->wParam, 0, state, &c, 0) != 1) return FALSE;
    if (GetKeyState(VK_CONTROL) < 0 && msg->wParam >= 'A' && msg->wParam <= 'Z') c = msg->wParam - 'A' + 1;
    // Posted characters precede the next hardware key. This keeps text
    // entry and Enter ordered even if SDL delivers the entire edit at once.
    enqueue(msg->hwnd, msg->message == WM_KEYDOWN ? WM_CHAR : WM_SYSCHAR, c, msg->lParam, false, true);
    return TRUE;
}

int WINAPI TranslateAcceleratorA(HWND, HACCEL, MSG*) { return 0; }

UINT_PTR WINAPI SetTimer(HWND h, UINT_PTR id, UINT interval, TIMERPROC proc)
{
    auto& d = desktop();
    if (!h && !id) id = ++d.serial;
    KillTimer(h, id);
    // Win32 USER_TIMER_MINIMUM and USER_TIMER_MAXIMUM, in milliseconds.
    interval = std::clamp(interval, 10U, 0x7fffffffU);
    d.timers.push_back({h, id, interval, proc, SDL_GetTicks()+interval});
    // OwnerDraw uses window timer 0. Report success without changing the
    // ID delivered by WM_TIMER or used by KillTimer(window, 0).
    return id ? id : 1;
}

BOOL WINAPI KillTimer(HWND h, UINT_PTR id)
{
    auto& timers = desktop().timers;
    auto t = std::find_if(timers.begin(), timers.end(), [=](auto& i) { return i.handle == h && i.id == id; });
    if (t == timers.end()) return FALSE;
    timers.erase(t);
    return TRUE;
}

BOOL WINAPI RegisterHotKey(HWND h, int id, UINT modifiers, UINT vk)
{
    if ((h && !find(h)) || !vk || vk > 255 ||
        (modifiers & ~(MOD_SHIFT | MOD_ALT | MOD_CONTROL | MOD_WIN | hotkey_no_repeat))) return FALSE;
    auto& keys = desktop().hotkeys;
    for (const auto& k : keys)
        if (k.key == vk && !((k.modifiers ^ modifiers) & ~hotkey_no_repeat)) return FALSE;
    keys.push_back({h, id, modifiers, vk});
    return TRUE;
}

BOOL WINAPI UnregisterHotKey(HWND h, int id)
{
    auto& keys = desktop().hotkeys;
    auto it = std::find_if(keys.begin(), keys.end(), [=](const auto& k) { return k.target == h && k.id == id; });
    if (it == keys.end()) return FALSE;
    keys.erase(it);
    return TRUE;
}

SHORT WINAPI GetKeyState(int vk) { return unsigned(vk) < 256 ? desktop().message_keys[vk].load() : 0; }
SHORT WINAPI GetAsyncKeyState(int vk) { return unsigned(vk) < 256 ? desktop().keys[vk].fetch_and(SHORT(0x8000)) : 0; }
UINT WINAPI MapVirtualKeyA(UINT code, UINT type)
{
    switch (type) {
    case MAPVK_VK_TO_VSC: return virtual_key(code).scan;
    case MAPVK_VSC_TO_VK: case MAPVK_VSC_TO_VK_EX: return key(code).vk;
    case MAPVK_VK_TO_CHAR: {
        const auto k = virtual_key(code);
        return k.vk >= 'A' && k.vk <= 'Z' ? k.vk : k.plain;
    }
    default: return 0;
    }
}

int WINAPI ToAscii(UINT code, UINT, const BYTE* state, WORD* out, UINT)
{
    auto k = virtual_key(code);
    if (!out || !k.plain) return 0;
    bool upper = (code & ww_shift_bit) || (state && (state[VK_SHIFT] & 0x80));
    if (state && (state[VK_CAPITAL] & 1) && k.vk >= 'A' && k.vk <= 'Z') upper = !upper;
    *out = upper ? k.shift : k.plain;
    return 1;
}

int WINAPI GetKeyNameTextA(LONG param, LPSTR out, int n)
{
    if (n <= 0 || !out) return 0;
    const auto scan = SDL_Scancode((param >> 16) & 255);
    const char* name = SDL_GetScancodeName(scan);
    return std::min(n-1, std::snprintf(out, n, "%s", name ? name : ""));
}

HWND WINAPI GetCapture() { return desktop().capture; }
HWND WINAPI SetCapture(HWND h)
{
    if (h && !find(h)) return nullptr;
    auto old = desktop().capture.exchange(h);
    if (old && old != h) SendMessageA(old, WM_CAPTURECHANGED, 0, LPARAM(h));
    return old;
}
BOOL WINAPI ReleaseCapture() { SetCapture(nullptr); return TRUE; }
BOOL WINAPI GetCursorPos(POINT* p)
{
    if (!p) return FALSE;
    p->x = desktop().x;
    p->y = desktop().y;
    return TRUE;
}

BOOL WINAPI SetCursorPos(int x, int y)
{
    auto& d = desktop();
    d.x = x;
    d.y = y;
    d.has_pointer = true;
    if (d.sdl && SDL_IsMainThread() && d.input_active) {
        POINT local{x, y};
        ScreenToClient(d.top, &local);
        float px = local.x, py = local.y;
        if (d.renderer) to_window(px, py, &px, &py);
        d.window_point = {px, py};
        if (!d.offscreen) SDL_WarpMouseInWindow(d.sdl, px, py);
    }
    return TRUE;
}

int WINAPI ShowCursor(BOOL enable)
{
    auto& d = desktop();
    d.cursor_visible += enable ? 1 : -1;
    if (!d.offscreen && SDL_IsMainThread()) {
        if (d.cursor_visible >= 0) SDL_ShowCursor();
        else SDL_HideCursor();
    }
    return d.cursor_visible;
}

HCURSOR WINAPI LoadCursorA(HINSTANCE, LPCSTR)
{
    return desktop().initialized ? reinterpret_cast<HCURSOR>(SDL_GetDefaultCursor()) : nullptr;
}
HCURSOR WINAPI SetCursor(HCURSOR cursor)
{
    auto& d = desktop();
    HCURSOR prev = d.cursor;
    d.cursor = cursor;
    if (cursor && SDL_IsMainThread()) SDL_SetCursor(reinterpret_cast<SDL_Cursor*>(cursor));
    return prev;
}
