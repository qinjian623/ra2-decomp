// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include <ctime>
#include "always.h"
#include "components.h"
#include "globals.h"
#include "misc.h"
#include "keyboard.h"
#include "windlg.h"
#include "winstub.h"
#include "msgloop.h"
#include "window.h"
#include <commctrl.h>

BOOL Get_Dialog_Resolution(unsigned short, DLGPROC, int, POINT&);
extern bool WindowedMode;
extern KeyboardClass* Keyboard;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "game dialog check %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {
int command;
int notification;
int waits;
bool service_dialog()
{
    ++waits;
    return false;
}

void CALLBACK finish_dialog(HWND dialog, UINT, UINT_PTR id, DWORD)
{
    KillTimer(dialog, id);
    WS_Destroy_Dialog(dialog, 43);
}
INT_PTR CALLBACK procedure(HWND, UINT msg, WPARAM w, LPARAM)
{
    if (msg == WM_COMMAND) {
        command = LOWORD(w);
        notification = HIWORD(w);
        return TRUE;
    }
    return FALSE;
}

bool press(SDL_Scancode code)
{
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = code;
    event.key.down = true;
    if (!SDL_PushEvent(&event)) return false;
    event.type = SDL_EVENT_KEY_UP;
    event.key.down = false;
    return SDL_PushEvent(&event);
}

bool focus(bool active)
{
    SDL_Event event{};
    event.type = active ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
    if (!SDL_PushEvent(&event)) return false;
    Windows_Message_Handler();
    return GameInFocus == active;
}

int shifted_input(WWKeyboardClass& keyboard)
{
    keyboard.Clear();
    SDL_Event shift{};
    shift.type = SDL_EVENT_KEY_DOWN;
    shift.key.scancode = SDL_SCANCODE_LSHIFT;
    shift.key.down = true;
    CHECK(SDL_PushEvent(&shift) && press(SDL_SCANCODE_A) && press(SDL_SCANCODE_1));
    shift.type = SDL_EVENT_KEY_UP;
    shift.key.down = false;
    CHECK(SDL_PushEvent(&shift) && press(SDL_SCANCODE_A) && press(SDL_SCANCODE_1));
    Windows_Message_Handler();

    // The full chord is already released. Translate each buffered key twice
    // as EditClass::Action does when it accepts a printable character.
    constexpr char text[] = "A!a1";
    int n = 0, releases = 0;
    while (keyboard.Check()) {
        const auto code = keyboard.Get();
        const unsigned vk = code & 0xff;
        if (vk != 'A' && vk != '1') continue;
        if (code & WWKEY_RLS_BIT) {
            CHECK(!keyboard.To_ASCII(code));
            ++releases;
            continue;
        }
        CHECK(n < 4 && bool(code & WWKEY_SHIFT_BIT) == (n < 2));
        CHECK(MapVirtualKeyA(code, MAPVK_VK_TO_VSC) == (vk == 'A' ? SDL_SCANCODE_A : SDL_SCANCODE_1));
        CHECK(MapVirtualKeyA(code, MAPVK_VK_TO_CHAR) == vk);
        CHECK(keyboard.To_ASCII(code) == text[n]);
        CHECK(keyboard.To_ASCII(code) == text[n]);
        ++n;
    }
    CHECK(n == 4 && releases == 4);
    CHECK(!keyboard.To_ASCII(WWKEY_CTRL_BIT | 'X'));
    CHECK(!keyboard.To_ASCII(WWKEY_ALT_BIT | WWKEY_SHIFT_BIT | 'A'));
    return 0;
}

bool game_input()
{
    Windows_Message_Handler();
    Keyboard->Clear();
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.down = true;
    event.key.scancode = SDL_SCANCODE_LCTRL;
    if (!SDL_PushEvent(&event)) return false;
    // The game must still see Ctrl+X after the left key is released.
    event.key.scancode = SDL_SCANCODE_RCTRL;
    if (!SDL_PushEvent(&event)) return false;
    event.type = SDL_EVENT_KEY_UP;
    event.key.down = false;
    event.key.scancode = SDL_SCANCODE_LCTRL;
    if (!SDL_PushEvent(&event)) return false;
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.down = true;
    event.key.scancode = SDL_SCANCODE_X;
    if (!SDL_PushEvent(&event)) return false;
    int count = 0;
    auto windows = SDL_GetWindows(&count);
    event = {};
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.windowID = count == 1 ? SDL_GetWindowID(windows[0]) : 0;
    SDL_free(windows);
    event.button.button = SDL_BUTTON_RIGHT;
    event.button.clicks = 1;
    event.button.down = true;
    if (!event.button.windowID || !ra2::window::to_window(210.5f, 115.5f, &event.button.x, &event.button.y) ||
        !SDL_PushEvent(&event)) return false;
    Windows_Message_Handler();
    if (!Keyboard->Down(KN_LCTRL) || !Keyboard->Down(KN_X) || !Keyboard->Down(KN_RMOUSE)) return false;
    if (!focus(false) || GetFocus() || Keyboard->Down(KN_LCTRL) || Keyboard->Down(KN_X) ||
        Keyboard->Down(KN_RMOUSE)) return false;
    int down = 0, up = 0;
    while (Keyboard->Check()) {
        auto k = Keyboard->Get();
        auto& bits = k & WWKEY_RLS_BIT ? up : down;
        switch (k & 255) {
        case VK_CONTROL: bits |= 1; break;
        case 'X':
            if (!(k & WWKEY_RLS_BIT) && !(k & WWKEY_CTRL_BIT)) return false;
            bits |= 2;
            break;
        case VK_RBUTTON:
            if (Keyboard->MouseQX != 210 || Keyboard->MouseQY != 115) return false;
            bits |= 4;
            break;
        }
    }
    if (down != 7 || up != 7 || !focus(true) || GetFocus() != MainWindow) return false;

    // Create_Main_Window registers without CS_DBLCLKS. A double-click
    // message would insert an extra release in the game's keyboard queue.
    Keyboard->Clear();
    for (int click = 1; click <= 2; ++click) {
        event.button.clicks = click;
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        event.button.down = true;
        if (!SDL_PushEvent(&event)) return false;
        event.type = SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.down = false;
        if (!SDL_PushEvent(&event)) return false;
    }
    Windows_Message_Handler();
    for (int i = 0; i < 4; ++i) {
        if (!Keyboard->Check()) {
            std::fprintf(stderr, "No right mouse event %d\n", i);
            return false;
        }
        const auto key = Keyboard->Get();
        if ((key & 255) != VK_RBUTTON || bool(key & WWKEY_RLS_BIT) != bool(i & 1) ||
            Keyboard->MouseQX != 210 || Keyboard->MouseQY != 115) {
            std::fprintf(stderr, "Mouse event %d, key 0x%x at %d, %d\n",
                         i, key, int(Keyboard->MouseQX), int(Keyboard->MouseQY));
            return false;
        }
    }
    // The low bit in GetAsyncKeyState also reports a recent click.
    // Only the high bit means the player is still holding the button.
    return !Keyboard->Check() && !(GetAsyncKeyState(VK_RBUTTON) & 0x8000) &&
           !Keyboard->Down(KN_RMOUSE);
}
} // namespace

int main()
{
    ra2::EngineComponents components;
    CHECK(ra2::window::initialize());
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    struct Cleanup {
        ~Cleanup() {
            if (MainWindow) DestroyWindow(MainWindow);
            Keyboard = nullptr;
            ra2::window::shutdown();
        }
    } cleanup;
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    WindowedMode = GameInFocus = true;
    Create_Main_Window(ProgramInstance, SW_SHOWNORMAL, 800, 600);
    CHECK(MainWindow);
    CHECK(game_input());
    CHECK(shifted_input(keyboard) == 0);
    POINT size{};
    CHECK(Get_Dialog_Resolution(198, procedure, 0, size));
    CHECK(size.x == 300 && size.y == 163 && GetFocus() == MainWindow);
    auto menu = WS_Create_Dialog(ProgramInstance, 226, MainWindow, procedure, TRUE);
    CHECK(menu && WS_Has_Dialog(menu) && WS_Find_Dialog(226) == menu);
    CHECK(GetWindowLongA(menu, DWL_DLGPROC) == LONG(procedure));
    RECT rect{};
    CHECK(Get_Display_Rect(GetDlgItem(menu, 1667), &rect));
    CHECK(rect.left == 638 && rect.top == 203 && rect.right > rect.left && rect.bottom > rect.top);
    CHECK(press(SDL_SCANCODE_TAB) && press(SDL_SCANCODE_TAB) && press(SDL_SCANCODE_RETURN));
    Windows_Message_Handler();
    CHECK(command == 1667);
    auto options = WS_Create_Dialog(ProgramInstance, 213, MainWindow, procedure, TRUE);
    CHECK(options && g_DialogCount == 2 && WS_Next_Lower_Dialog(options) == menu);
    CHECK(WS_Top_Window_ID() == 213 && WS_Next_Upper_Dialog(menu) == options);
    CHECK(SendDlgItemMessageA(options, 1322, TBM_GETRANGEMAX, 0, 0) == 100);
    CHECK(SendDlgItemMessageA(options, 1773, CB_GETDROPPEDCONTROLRECT, 0, LPARAM(&rect)));
    CHECK(rect.left == 351 && rect.top == 86 && rect.bottom - rect.top == 121);
    auto audio = WS_Create_Dialog(ProgramInstance, 184, MainWindow, procedure, TRUE);
    auto list = GetDlgItem(audio, 1328);
    CHECK(audio && list && g_DialogCount == 3);
    CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(L"Track 1")) == 0);
    CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(L"Track 2")) == 1);
    CHECK(SendMessageA(list, LB_SETITEMDATA, 1, 17) == 0);
    SetFocus(list);
    CHECK(focus(false) && !GetFocus() && focus(true) && GetFocus() == list);
    CHECK(press(SDL_SCANCODE_DOWN) && press(SDL_SCANCODE_DOWN));
    Windows_Message_Handler();
    CHECK(command == 1328 && notification == LBN_SELCHANGE);
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 1 && SendMessageA(list, LB_GETITEMDATA, 1, 0) == 17);
    // Removing an intermediate dialog must also remove all the dialogs
    // above it and stop routing input to their controls.
    CHECK(WS_Destroy_Dialog(options, 17));
    CHECK(!IsWindow(audio) && !IsWindow(list) && !IsWindow(options) && g_DialogCount == 1);
    CHECK(WS_Top_Window() == menu && WS_Top_Window_ID() == 226 && GetFocus() == menu);
    CHECK(WS_Destroy_Dialog(menu, 39));
    CHECK(!WS_Top_Window() && !g_DialogCount && g_LastResponse == 39 && GetFocus() == MainWindow);
    Windows_Message_Handler();
    // A waiting dialog should service timers and callbacks without spinning.
    SurfacesRestored = false;
    auto waiting = WS_Create_Dialog(ProgramInstance, 226, MainWindow, procedure, TRUE);
    CHECK(waiting && SetTimer(waiting, 1, 200, finish_dialog));
    const auto start = SDL_GetTicks();
    const auto cpu = std::clock();
    CHECK(WS_Wait_Dialog(waiting, service_dialog, false, false, true) == 43);
    const auto elapsed = SDL_GetTicks() - start;
    std::printf("windlg: %d callbacks, %llu ms elapsed, %.2f ms CPU\n", waits,
                (unsigned long long)elapsed, 1000.0 * (std::clock() - cpu) / CLOCKS_PER_SEC);
    CHECK(!WS_Has_Dialog(waiting) && GetFocus() == MainWindow);
    CHECK(waits > 0 && waits <= int(elapsed / 4) + 3);
    std::puts("windlg: measured template, resized controls, dispatched menu keys and restored dialog stack");
}
