// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "ccfile.h"
#include "cd.h"
#include "cell.h"
#include "command.h"
#include "_command.h"
#include "index.h"
#include "conquer.h"
#include "input_events.h"
#include "loaddlg.h"
#include "house.h"
#include "houstype.h"
#include "goptions.h"
#include "gamedlg.h"
#include "linux_scroll.h"
#include "mainloop.h"
#include "mainopt.h"
#include "msgloop.h"
#include "_surface.h"
#include "surface.h"
#include "bsurface.h"
#include "ldprgmgr.h"
#include "win.h"
#include "mapsel.h"
#include "saveload.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "unit.h"
#include "ebolt.h"
#include "rules.h"
#include "windlg.h"
#include "window.h"
#include "mission_test.h"
#include "engine_session.h"
#include "playcd.h"
#include "owner_input_probe.h"
#include "../window/capture.h"

extern KeyboardClass* Keyboard;
void Init_Commands();
#ifdef RA2_TEST_ENGINE_MENU
int exercise_engine_menu();
#endif
int AudioDeviceAvailable();
extern bool SpeedControlEnabled; // -SPEEDCONTROL

namespace {
constexpr int save_frame = 35;
constexpr int end_frame = 300;
struct Commands {
    Commands() { Init_Commands(); }
    ~Commands()
    {
        HotkeyCommands.Clear();
        for (int i = 0; i < AllCommands.Count(); ++i) delete AllCommands[i];
        AllCommands.Clear();
    }
};

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "mission_test:%d: %s\n", __LINE__, #expr); return 1; } } while (false)

struct Mission {
    Mission()
    {
        GameActive = true;
        Scen->RandomNumber = Seed = 12345;
        NonCriticalRandomNumber = Seed;
    }
    ~Mission()
    {
        if (Session.Is_In_Game()) Session.Pause();
        TacticalActive = ScenarioActive = GameActive = false;
        Clear_Scenario();
    }
};

bool acknowledged = false;
void CALLBACK acknowledge_error(HWND window, UINT, UINT_PTR timer, DWORD)
{
    if (HWND dialog = WS_Find_Dialog(206)) {
        if (HWND ok = GetDlgItem(dialog, 1454)) {
            KillTimer(window, timer);
            acknowledged = true;
            SendMessageA(ok, BM_CLICK, 0, 0);
        }
    }
}

// Include the full error path. With Shroud=no, a failed terrain load must
// not refresh the radar before it has a drawing surface.
int reject_incomplete()
{
    Mission mission;
    const int before = ScenarioInit;
    CHECK(SetTimer(MainWindow, 124, 20, acknowledge_error));
    const bool ok = Read_Scenario("MISSION.MAP");
    KillTimer(MainWindow, 124);
    CHECK(!ok && acknowledged && !WS_Find_Dialog(206));
    CHECK(!Scen->IsReadingScenario && ScenarioInit == before);
    return 0;
}

// Draw with the same scenario as F1 without taking over the playing surface.
void probe_loading_screen()
{
    LoadProgressMgr screen;
    screen.Compute_Rects();
    screen.Load_Mixes();
    screen.Draw();
    screen.Draw(); // preview followed by scenario initialization
    const auto painted = [&](int x, int y, int w, int h) {
        if (!screen.ProgressSurface) return false;
        for (int j = y; j < y + h; ++j)
            for (int i = x; i < x + w; ++i)
                if (screen.ProgressSurface->Get_Pixel(Point2D(i, j))) return true;
        return false;
    };
    const auto& title = screen.TitleBarRect;
    const auto& area = screen.PictureRect;
    std::printf("ra2: loading %s title=%d text=%d picture=%d\n", Scen->ScenarioName,
                painted(title.X + 10, title.Y + 8, 260, 30),
                painted(area.X + 32, area.Y + 24, 400, 48),
                painted(area.X, area.Y, 16, 10));
    screen.Release();
}

bool briefing_ok;
int briefing_ticks;
Uint64 briefing_deadline;

void CALLBACK read_briefing(HWND, UINT, UINT_PTR, DWORD)
{
    if (SDL_GetTicks() > briefing_deadline) {
        std::fprintf(stderr, "briefing timed out in dialog %d\n", WS_Top_Window_ID());
        std::abort();
    }
    HWND dialog = WS_Find_Dialog(268);
    if (!dialog || !IsWindowVisible(dialog) || WS_Top_Window_ID() != 268 ||
        !GetWindowLongA(dialog, DWL_USER)) return;
    // Display_Dialog clears input after showing the window. A timer can fire
    // during that clear on slow builds. Wait for a second tick and keep the
    // timeout running until the dialog actually closes.
    if (++briefing_ticks != 2) return;
    char expected[4096]{}, text[4096]{};
    const int length = GetWindowTextA(GetDlgItem(dialog, 1767), text, sizeof(text));
    briefing_ok = length > 0 && !ScenarioActive &&
        WideCharToMultiByte(CP_UTF8, 0, Scen->BriefingText, -1, expected, sizeof(expected), nullptr, nullptr) &&
        !std::strcmp(text, expected) && !std::strncmp(Scen->BriefingCSF, "TRIAL:", 6) &&
        std::strncmp(text, "MISSING:", 8) && std::strncmp(text, "***FATAL", 8);
    if (std::getenv("RA2_TEST_BRIEFING_TITLE")) {
        char title[4096]{};
        if (!WideCharToMultiByte(CP_UTF8, 0, Scen->Description, -1, title, sizeof(title), nullptr, nullptr))
            briefing_ok = false;
        std::printf("ra2: mission title %s %s\n", Scen->ScenarioName, title);
    }
    std::printf("ra2: briefing %s [%s] %s\n", Scen->ScenarioName, briefing_ok ? "OK" : "FAILED", text);
    if (!ra2::events::push_key(SDL_SCANCODE_ESCAPE)) {
        briefing_ok = false;
        SendMessageA(GetDlgItem(dialog, 1059), BM_CLICK, 0, 0);
    }
}

bool cancelled, escape;
void CALLBACK cancel_prompt(HWND window, UINT, UINT_PTR timer, DWORD)
{
    if (HWND dialog = WS_Find_Dialog(269)) {
        KillTimer(window, timer);
        if (HWND cancel = GetDlgItem(dialog, 1472)) {
            if (escape) {
                cancelled = ra2::events::push_key(SDL_SCANCODE_ESCAPE);
            } else {
                cancelled = true;
                SendMessageA(cancel, BM_CLICK, 0, 0);
            }
        }
    }
}

int reject_missing_disc()
{
    // Exercise Start_Scenario's insert-disc dialog, including cleanup on cancel.
    const int suspended = Session.Suspended;
    for (bool key : {false, true}) {
        escape = key;
        cancelled = false;
        CHECK(SetTimer(MainWindow, 123, 20, cancel_prompt));
        const bool started = Start_Scenario("MISSION.MAP", true, CAMPAIGN_NONE);
        KillTimer(MainWindow, 123);
        CHECK(cancelled && !started && Session.Suspended == suspended);
        CHECK(!WS_Find_Dialog(269) && !Units.Count());
    }
    std::puts("Cancelled missing disc prompt");
    return 0;
}

// Use the real, nested modal dialogs. The timer runs on the SDL event
// thread so each step can wait until its window has actually been shown.
struct MenuStep { int dialog, button; };
constexpr MenuStep menu[] = {
    {181,1311}, {692,1735}, {206,1454}, // save to an empty slot, dismiss confirmation
    {181,1310}, {183,1670},             // check the load list and go back
    {181,1311}, {692,1735}, {288,IDCANCEL}, // request an overwrite and decline it
    {692,1670},                         // Esc in the save field cancels the dialog
    {181,1313}, {3003,1325}, {184,1670}, // game controls, audio and back
    {3003,1324}, {163,1670}, {3003,1670}, // keyboard and back to options
    {181,1314}, {182,1670}               // open abort prompt and resume
};
constexpr MenuStep resume[] = {{181,1670}};
constexpr MenuStep leave[] = {{181,1314}, {182,1737}};
constexpr char removal_slot[] = "溪岸雾港第二十二次进攻.sav";
constexpr MenuStep files[] = {
    {181,1312}, {693,1736}, {288,IDCANCEL}, // cancel deletion and find the same entry again
    {693,1736}, {288,1454}, {693,1670},    // confirm removal of the temporary slot
    {181,1310}, {183,1039},                // select the earlier named save
    {269,1472}, {183,1670}, {181,1670}     // no retail disc, cancel and resume unchanged
};

struct MenuDriver {
    const MenuStep* path;
    int steps, next = 0;
    bool checked_list = false, choosing = false;
    ra2::window::probe::MissionInput input;
    Uint64 deadline = 0;
    static inline MenuDriver* active;
    template<size_t N> explicit MenuDriver(const MenuStep (&plan)[N]) : path(plan), steps(N) {}

    void select(HWND list, const wchar_t* description, const char* file = nullptr)
    {
        const int count = SendMessageA(list, LB_GETCOUNT, 0, 0);
        for (int row = 0; row < count; ++row) {
            auto data = SendMessageA(list, LB_GETITEMDATA, row, 0);
            if (!data || data == LB_ERR) continue;
            auto* entry = reinterpret_cast<FileEntryClass*>(data);
            if (description ? wcscmp(entry->Descr, description) != 0 : entry->Valid) continue;
            if (file && strcasecmp(entry->Filename, file)) continue;
            SendMessageA(list, LB_SETCURSEL, row, 0);
            return;
        }
        std::fprintf(stderr, "mission menu: missing save at step %d\n", next);
        std::abort();
    }

    bool run()
    {
        deadline = SDL_GetTicks() + 8000;
        active = this;
        if (!SetTimer(MainWindow, 124, 30, respond)) {
            active = nullptr;
            return false;
        }
        Ingame_Menu_Dialog();
        KillTimer(MainWindow, 124);
        active = nullptr;
        return next == steps && (path == resume || path == leave || checked_list) &&
               SpecialDialog == SDLG_NONE && !WS_Find_Dialog(181);
    }

    static void CALLBACK respond(HWND window, UINT, UINT_PTR timer, DWORD)
    {
        if (active) active->advance(window, timer);
    }

    void advance(HWND window, UINT_PTR timer)
    {
        if (SDL_GetTicks() > deadline) {
            std::fprintf(stderr, "mission menu: step %d timed out in dialog %d\n", next, WS_Top_Window_ID());
            std::abort();
        }
        if (next == steps) return;
        if (path[next].button == 1325 && !AudioDeviceAvailable()) next += 2;
        const auto step = path[next];
        HWND dialog = WS_Find_Dialog(step.dialog);
        if (!dialog || !IsWindowVisible(dialog) || WS_Top_Window_ID() != step.dialog) return;
        HWND button = GetDlgItem(dialog, step.button);
        if (!button || !IsWindowEnabled(button)) return;
        if (!next && (path == resume || path == leave)) {
            int width, height;
            std::vector<unsigned short> pixels;
            if (!ra2::window::capture_frame(pixels, width, height)) std::abort();
            // Ignore the options on the right. A solid fill here means the
            // paused map was lost before the dialog became visible.
            unsigned changes = 0;
            for (int y = 0; y < height; y += 8)
                for (int x = 8; x < width / 2; x += 8)
                    changes += pixels[y * width + x] != pixels[y * width + x - 8];
            if (changes < 30) {
                std::fprintf(stderr, "paused map is blank (%u changes)\n", changes);
                std::abort();
            }
        }
        if (step.dialog == 692) {
            const bool overwrite = next + 1 < steps && path[next + 1].dialog == 288;
            if (overwrite || step.button == 1670) {
                auto list = GetDlgItem(dialog, 1319);
                select(list, L"霜桥突围");
                SendMessageA(dialog, WM_COMMAND, MAKEWPARAM(1319, LBN_SELCHANGE), LPARAM(list));
                input.load_list(list);
                input.save_field(GetDlgItem(dialog, 1318));
                ra2::window::probe::press(overwrite ? SDL_SCANCODE_RETURN : SDL_SCANCODE_ESCAPE);
                ++next;
                return;
            }
            if (!input.edit_stage) select(GetDlgItem(dialog, 1319), nullptr);
            // Use the same text and key events as an input method. The engine
            // replaces the template Edit with its own NewEditHandler when art is loaded.
            HWND edit = GetDlgItem(dialog, 1318);
            if (!input.edit_stage && GetFocus() != edit) SetFocus(edit);
            if (!input.edit(edit)) return;
            SDL_Event text{};
            text.type = SDL_EVENT_TEXT_INPUT;
            text.text.text = "霜桥突围草稿";
            if (!SDL_PushEvent(&text) || !ra2::events::push_key(SDL_SCANCODE_BACKSPACE) ||
                !ra2::events::push_key(SDL_SCANCODE_BACKSPACE) || !ra2::events::push_key(SDL_SCANCODE_RETURN)) {
                std::fputs("mission: cannot enter a save description\n", stderr);
                std::abort();
            }
            ++next;
            return;
        }
        if (step.dialog == 163) {
            if (input.keyboard(dialog)) ++next;
            return;
        }
        if (step.dialog == 183) {
            // Cancelling the media prompt reveals the load list before
            // LoadOptionsClass::Dialog resets State. A timer tick inside
            // that callback must not click Back until it can be accepted.
            auto* load = reinterpret_cast<LoadOptionsClass*>(GetWindowLongA(dialog, DWL_USER));
            if (!load || load->State != LoadOptionsClass::STATE_PENDING) return;
            select(GetDlgItem(dialog, 1317), L"霜桥突围");
            input.load_list(GetDlgItem(dialog, 1317));
            checked_list = true;
        }
        if (step.dialog == 693 && step.button == 1736) {
            auto list = GetDlgItem(dialog, 1320);
            select(list, L"溪岸&雾港", removal_slot);
            input.load_list(list, "溪岸&雾港");
            // Enter must open the same original confirmation as the mouse.
            // Cancel that first prompt, then use the existing button path.
            if (next + 1 < steps && path[next + 1].button == IDCANCEL) {
                SetFocus(list);
                if (GetFocus() != list) std::abort();
                ra2::window::probe::press(SDL_SCANCODE_RETURN);
                ++next;
                return;
            }
        }
        if (step.dialog == 288) {
            if (!choosing) {
                if (path == files) input.confirm_delete(dialog, "溪岸&雾港");
                if (GetFocus() != GetDlgItem(dialog, IDCANCEL)) {
                    std::fputs("mission: prompt did not start on Cancel\n", stderr);
                    std::abort();
                }
                MSG repeat{};
                repeat.hwnd = GetFocus();
                repeat.message = WM_KEYDOWN;
                repeat.wParam = VK_RETURN;
                repeat.lParam = (1L << 30) | 1;
                auto result = reinterpret_cast<int*>(GetWindowLongA(dialog, DWL_USER));
                if (!result || !IsDialogMessageA(dialog, &repeat) || *result >= 0) std::abort();
                if (path == menu) {
                    ++next;
                    ra2::window::probe::press(SDL_SCANCODE_RETURN); // default is No
                    return;
                }
                choosing = true;
                ra2::window::probe::press(SDL_SCANCODE_TAB);
                return;
            }
            if (GetFocus() != GetDlgItem(dialog, 1454)) return;
            choosing = false;
            ++next;
            ra2::window::probe::press(step.button == IDCANCEL ? SDL_SCANCODE_ESCAPE : SDL_SCANCODE_RETURN);
            return;
        }
        ++next;
        PostMessageA(button, BM_CLICK, 0, 0);
    }
};

bool click(const Coord& coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D pixel;
    if (!TacticalMap->Coord_To_Pixel(coord, pixel)) return false;
    return ra2::events::push_click(SDL_Point{pixel.X + TacticalRect.X, pixel.Y + TacticalRect.Y}, button);
}

void trace()
{
    std::printf("tick %d %d %d %d", Frame, int(Scen->LocalFlags[10].Value),
                int(Scen->GlobalFlags[12].Value), Units.Count());
    for (int i = 0; i < Units.Count(); ++i) {
        const auto& unit = *Units[i];
        const auto& pos = unit.PositionCoord;
        std::printf(" %d %d %d %d %d %d", unit.House->HeapID, int(pos.X), int(pos.Y), int(pos.Z),
                    unit.Strength, int(unit.Get_Mission()));
    }
    std::putchar('\n');
}

// A broken first link must not clear the current mission, hide a later
// usable link, or make the normal map selection dialog crash.
int check_map_choices()
{
    const auto stage = Scen->Stage;
    char name[sizeof(Scen->ScenarioName)]{};
    std::strcpy(name, Scen->ScenarioName);
    Scen->Stage = 0;
    auto missing = [&](bool automatic) {
        acknowledged = false;
        if (!SetTimer(MainWindow, 124, 20, acknowledge_error)) return false;
        const char* result = automatic ? Map_Select_Advance(Scen, "ABSENT.MAP") : Map_Selection(Scen);
        KillTimer(MainWindow, 124);
        return !result && acknowledged && !WS_Find_Dialog(206) &&
               Scen->Stage == 0 && !std::strcmp(name, Scen->ScenarioName);
    };
    CHECK(missing(true) && missing(false));
    CHECK(Map_Select_Advance(Scen, "next.map") && Scen->Stage == 1);
    CHECK(!std::strcmp(Scen->ScenarioName, "NEXT.MAP"));
    Scen->Stage = stage;
    Scen->Set_Scenario_Name(name);
    std::puts("Rejected missing campaign destinations and found the next mission");
    return 0;
}

#ifdef RA2_TEST_ENGINE_MENU
// Use the game's controls dialog and its native slider notifications.
struct SpeedControl {
    static inline int step = 0;
    static inline Uint64 deadline = 0;
    static void CALLBACK advance(HWND root, UINT, UINT_PTR timer, DWORD)
    {
        auto dialog = WS_Find_Dialog(3003);
        if (!dialog || !IsWindowVisible(dialog) || !GetWindowLongA(dialog, DWL_USER)) return;
        auto slider = GetDlgItem(dialog, 1321);
        auto label = GetDlgItem(dialog, 1649);
        auto expect = [&](int value, const wchar_t* text) {
            wchar_t name[48]{};
            SendMessageA(label, 0x4b3, std::size(name), LPARAM(name));
            const int pos = SendMessageA(slider, TBM_GETPOS, 0, 0);
            if (pos == value && !wcscmp(text, name)) return true;
            std::fprintf(stderr,"ra2: speed step %d, position %d instead of %d, label starts %d\n",
                         step,pos,value,int(name[0]));
            return false;
        };
        if (SDL_GetTicks() < deadline && slider && label && IsWindowEnabled(slider)) {
            SetFocus(slider);
            switch (step) {
            case 0: ++step; ra2::window::probe::press(SDL_SCANCODE_HOME); return;
            case 1:
                if (!expect(0, L"Slowest")) break;
                ++step;
                ra2::window::probe::press(SDL_SCANCODE_RIGHT);
                return;
            case 2:
                if (!expect(1,L"Slower")) break;
                ++step;
                SendMessageA(slider, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
                return;
            case 3:
                if (!expect(2,L"Slow")) break;
                ++step;
                ra2::window::probe::press(SDL_SCANCODE_END);
                return;
            case 4:
                if (!expect(6,L"Fastest")) break;
                ++step;
                SendMessageA(slider, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
                return;
            case 5:
                if (!expect(5,L"Faster") ||
                    ra2::game::scroll_method(dialog, -1) != Options.Get_Scroll_Method()) break;
                ++step;
                SetFocus(GetDlgItem(dialog, ra2::game::scroll_method_id));
                ra2::window::probe::press(SDL_SCANCODE_END);
                return;
            case 6:
                if (ra2::game::scroll_method(dialog, -1) == 2 && ra2::game::edge_scroll(dialog, false)) {
                    SendDlgItemMessageA(dialog, ra2::game::edge_scroll_id, BM_SETCHECK, BST_UNCHECKED, 0);
                    ++step;
                }
                break;
            }
        }
        KillTimer(root, timer);
        PostMessageA(dialog, WM_COMMAND, 1670, 0);
    }

    static bool test()
    {
        GameControlsClass controls;
        deadline = SDL_GetTicks() + 8000;
        step = 0;
        if (!SetTimer(MainWindow, 127, 35, advance)) return false;
        controls.Dialog();
        KillTimer(MainWindow, 127);
        return step == 7 && Options.GameSpeed == 1 && Options.ScrollMethod == 2 && !Options.AutoScroll;
    }
};

// Also exercise the stack-based construction used by the map browser. Start
// with nonzero storage so this cannot pass by chance on a fresh stack page.
bool scenario_defaults()
{
    alignas(ScenarioClass) unsigned char storage[sizeof(ScenarioClass)];
    std::memset(storage, 0xcd, sizeof(storage));
    auto* fresh = ::new (storage) ScenarioClass;
    auto empty = [](const auto& flags) {
        for (const auto& flag : flags)
            if (flag.Value || flag.VariableName[0]) return false;
        return true;
    };
    const bool ok = empty(fresh->GlobalFlags) && empty(fresh->LocalFlags);
    fresh->~ScenarioClass();
    return ok;
}

// Use both the SDL event pump and the engine camera. A short drag can
// finish between ticks. A held drag must only repeat in continuous mode.
int camera_controls()
{
    Point2D low(-100000, -100000), high(100000, 100000);
    TacticalMap->Clamp_To_Tactical_Rect(low);
    TacticalMap->Clamp_To_Tactical_Rect(high);
    const Point2D center((low.X + high.X) / 2, (low.Y + high.Y) / 2);
    const int x = TacticalRect.X + TacticalRect.Width / 2;
    const int y = TacticalRect.Y + TacticalRect.Height / 2;
    CHECK(high.X - low.X > 256 && !GetCapture());
    auto pointer = [&](Uint32 kind, int px) {
        SDL_Event event{};
        event.type = kind;
        if (kind == SDL_EVENT_MOUSE_MOTION) {
            event.motion.windowID = ra2::window::probe::id();
            if (!ra2::window::to_window(px + .5f, y + .5f, &event.motion.x, &event.motion.y)) return false;
        } else {
            event.button.windowID = ra2::window::probe::id();
            event.button.button = SDL_BUTTON_RIGHT;
            event.button.clicks = 1;
            event.button.down = kind == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if (!ra2::window::to_window(px + .5f, y + .5f, &event.button.x, &event.button.y)) return false;
        }
        return SDL_PushEvent(&event);
    };
    constexpr auto down = SDL_EVENT_MOUSE_BUTTON_DOWN, up = SDL_EVENT_MOUSE_BUTTON_UP;
    constexpr auto move = SDL_EVENT_MOUSE_MOTION;
    auto expect = [&](int pixels) {
        auto p = TacticalMap->Get_Tactical_Position();
        if (p.X == center.X + pixels && p.Y == center.Y) return true;
        std::fprintf(stderr, "ra2: scroll method %d moved by %d,%d instead of %d,0\n",
                     Options.ScrollMethod, p.X - center.X, p.Y - center.Y, pixels);
        return false;
    };
    Options.ScrollRate = 3;
    Options.GameSpeed = 0;
    CHECK(!Options.AutoScroll);
    for (int method : {0, 1, 2}) {
        Options.ScrollMethod = method;
        const int amount = method == 0 ? 6 : method == 1 ? 72 : -72;
        TacticalMap->Set_Tactical_Position(center);
        CHECK(pointer(down, x) && pointer(up, x + 24));
        Windows_Message_Handler();
        CHECK(!GetCapture() && !Main_Loop() && expect(amount));
        TacticalMap->Set_Tactical_Position(center);
        CHECK(pointer(down, x));
        Windows_Message_Handler();
        CHECK(GetCapture() == MainWindow);
        CHECK(pointer(move, x + 3) && !Main_Loop() && !Main_Loop() && expect(0));
        CHECK(pointer(move, x + 24) && !Main_Loop() && !Main_Loop());
        auto first = TacticalMap->Get_Tactical_Position();
        CHECK(!Main_Loop() && !Main_Loop());
        auto last = TacticalMap->Get_Tactical_Position();
        if (method == 0) {
            CHECK(first.X > center.X && last.X > first.X);
        } else {
            CHECK(expect(amount) && first == last);
        }
        CHECK(pointer(up, method ? x : x + 24) && !Main_Loop() && !Main_Loop());
        CHECK(!GetCapture() && last == TacticalMap->Get_Tactical_Position());
    }
    TacticalMap->Set_Tactical_Position(center);
    CHECK(pointer(move, 0) && !Main_Loop() && !Main_Loop() && expect(0));
    Options.AutoScroll = true;
    CHECK(!Main_Loop() && !Main_Loop() && TacticalMap->Get_Tactical_Position().X < center.X);
    std::puts("ra2: short and held right drag, direction, threshold and edge scrolling OK");
    return 0;
}

int message_input()
{
    using namespace ra2::window;
    auto& messages = Session.Messages;
    auto* sdl = desktop().sdl;
    CHECK(!messages.Is_Edit() && GetFocus() == MainWindow && !SDL_TextInputActive(sdl));
    Keyboard->Clear();
    auto open = [&] {
        wchar_t prefix[] = L"> ";
        return messages.Add_Edit(0, TextPrintType(TPF_6PT_GRAD | TPF_USE_GRAD_PAL | TPF_FULLSHADOW),
                                 prefix, 0, -1) && SDL_TextInputActive(sdl);
    };
    auto consume = [&] {
        Windows_Message_Handler();
        KeyNumType key = KN_NONE;
        Message_Input(key);
        while (Keyboard->Check()) {
            key = Keyboard->Get();
            Message_Input(key);
        }
    };
    CHECK(open());
    SDL_Event preview{};
    preview.type = SDL_EVENT_TEXT_EDITING;
    preview.edit.windowID = probe::id();
    preview.edit.text = "qiao";
    preview.edit.start = 4;
    CHECK(SDL_PushEvent(&preview));
    probe::press(SDL_SCANCODE_RETURN);
    probe::press(SDL_SCANCODE_ESCAPE);
    consume();
    CHECK(messages.Is_Edit() && composing(MainWindow) && !*messages.Get_Edit_Buf());
    // The candidate window should follow the rendered line without
    // committing the preview or changing the outgoing message.
    messages.Draw();
    SDL_Rect line{};
    int caret = 0;
    CHECK(SDL_GetTextInputArea(sdl, &line, &caret));
    CHECK(!*messages.Get_Edit_Buf() && caret > 0 && line.w >= caret && line.h > 0);
    probe::commit("桥头A");
    consume();
    CHECK(messages.Is_Edit() && !composing(MainWindow) && !wcscmp(messages.Get_Edit_Buf(), L"桥头A"));
    probe::press(SDL_SCANCODE_BACKSPACE);
    consume();
    CHECK(!wcscmp(messages.Get_Edit_Buf(), L"桥头"));
    probe::press(SDL_SCANCODE_BACKSPACE);
    consume();
    CHECK(!wcscmp(messages.Get_Edit_Buf(), L"桥"));
    CHECK(SDL_PushEvent(&preview));
    consume();
    CHECK(composing(MainWindow));
    SetFocus(nullptr);
    CHECK(!composing(MainWindow) && !SDL_TextInputActive(sdl));
    SetFocus(MainWindow);
    CHECK(SDL_TextInputActive(sdl));
    probe::commit("北");
    consume();
    CHECK(!wcscmp(messages.Get_Edit_Buf(), L"桥北"));
    probe::press(SDL_SCANCODE_ESCAPE);
    consume();
    CHECK(!messages.Is_Edit() && !SDL_TextInputActive(sdl));
    CHECK(open() && !*messages.Get_Edit_Buf());
    probe::commit("收到");
    probe::press(SDL_SCANCODE_RETURN);
    consume();
    CHECK(!messages.Is_Edit() && !SDL_TextInputActive(sdl) && !wcscmp(messages.Get_Edit_Buf(), L"收到 "));
    // U+20000 occupies two UTF-16 units but one edit position.
    CHECK(open());
    probe::commit("桥𠀀北");
    consume();
    CHECK(!wcscmp(messages.Get_Edit_Buf(), L"桥𠀀北"));
    probe::press(SDL_SCANCODE_BACKSPACE);
    consume();
    CHECK(!wcscmp(messages.Get_Edit_Buf(), L"桥𠀀"));
    probe::press(SDL_SCANCODE_BACKSPACE);
    consume();
    CHECK(!wcscmp(messages.Get_Edit_Buf(), L"桥"));
    probe::commit("𠀀");
    probe::press(SDL_SCANCODE_RETURN);
    consume();
    CHECK(!messages.Is_Edit() && !wcscmp(messages.Get_Edit_Buf(), L"桥𠀀 "));

    // Only 97 UTF-16 units fit. Never keep half of the last character.
    messages.Set_Width(4096);
    for (int before : {95, 96}) {
        CHECK(open());
        const std::string paste = std::string(before, 'a') + "𠀀Z";
        probe::commit(paste.c_str());
        consume();
        const auto* value = messages.Get_Edit_Buf();
        CHECK(wcslen(value) == unsigned(before == 95 ? 97 : 96));
        CHECK(!wcscmp(value + before, before == 95 ? L"𠀀" : L""));
        messages.Remove_Edit();
    }

    auto style = TextPrintType(TPF_6PT_GRAD | TPF_USE_GRAD_PAL | TPF_FULLSHADOW);
    wchar_t row[120]{};
    for (int i = 0; i < 110; ++i) row[i] = L'a';
    wcscat(row, L"𠀀尾");
    CHECK(messages.Add_Message(nullptr, 71, row, 0, style, 100, true));
    CHECK(messages.Get_Message(71) && wcslen(messages.Get_Message(71)) == 110);
    CHECK(messages.Num_Messages() >= 2);
    messages.EnableOverflow = true;
    CHECK(open());
    std::string wrap = std::string(19, 'a') + "𠀀" + std::string(76, 'b');
    probe::commit(wrap.c_str());
    consume();
    CHECK(wcslen(messages.Get_Edit_Buf()) == 97);
    KeyNumType none = KN_NONE;
    CHECK(messages.Input(none, 0x20000) == 4);
    CHECK(wcslen(messages.Get_Overflow_Buf()) == 21 && !wcscmp(messages.Get_Overflow_Buf() + 19, L"𠀀"));
    CHECK(wcslen(messages.Get_Edit_Buf()) == 78 && !wcscmp(messages.Get_Edit_Buf() + 76, L"𠀀"));
    messages.Remove_Edit();

    CHECK(messages.Add_Message(L"Lee", 72, L"桥", 0, style, 100, true));
    CHECK(!messages.Concat_Message(L"Le", 72, L"头", 100));
    CHECK(messages.Concat_Message(L"Lee", 72, L"𠀀", 100));
    CHECK(!wcscmp(messages.Get_Message(72), L"Lee:桥𠀀"));
    messages.Set_Width(17);
    CHECK(!messages.Add_Message(nullptr, 73, L"A", 0, style, 100, true));
    CHECK(!messages.Concat_Message(L"Lee", 72, L"尾", 100));
    CHECK(!wcscmp(messages.Get_Message(72), L"Lee:桥𠀀"));
    messages.EnableOverflow = false;
    messages.Set_Width(TacticalRect.Width);
    std::puts("ra2: UTF-16 paste, deletion, word wrap, line limits and narrow labels OK");
    // A single paste can be longer than either of the engine's two buffers.
    CHECK(open());
    const std::string paste(512, 'x');
    probe::commit(paste.c_str());
    consume();
    CHECK(messages.Is_Edit() && *messages.Get_Edit_Buf() && wcslen(messages.Get_Edit_Buf()) < MAX_MESSAGE_LENGTH);
    messages.Remove_Edit();
    Keyboard->Clear();
    std::puts("ra2: original message line accepted SDL text, composition, erase, focus, cancel and submit");
    return 0;
}

// The owner may disappear between the shot and the bolt's last draw.
int electric_bolt_lifetime()
{
    CHECK(Units.Count() == 2 && !ActiveBoltList.Count());
    auto* unit = Units[1];
    CHECK(ParticleSystemTypes.Count());
    // The small test map has only one particle system.
    auto* previous = Rule->DefaultSparkSystem;
    Rule->DefaultSparkSystem = ParticleSystemTypes[0];
    auto* first = unit->FireEBolt(Units[0]);
    CHECK(first && unit->ElectricBolt == first && first->Owner == unit);
    first->Lifetime = 2;
    CHECK(Save_Game("bolt.sav", L"Electric bolt", false));
    CHECK(!unit->ElectricBolt && !first->Owner);
    auto* second = unit->FireEBolt(Units[0]);
    Rule->DefaultSparkSystem = previous;
    CHECK(second && unit->ElectricBolt == second && second->Owner == unit);
    second->Lifetime = 2;
    EBolt::Update_All_Bolts();
    CHECK(ActiveBoltList.Count() == 2 && unit->ElectricBolt == second);
    delete unit;
    CHECK(!second->Owner);
    EBolt::Update_All_Bolts();
    CHECK(!ActiveBoltList.Count());
    std::puts("ra2: detached electric bolts survive a save and unit destruction");
    return 0;
}

int display_changes()
{
    CHECK(scenario_defaults());
    Mission mission;
    CHECK(Read_Scenario("MISSION.MAP"));
    TacticalActive = ScenarioActive = true;
    Session.Resume();
    Options.GameSpeed = 0;
    Options.ShellWidth = 800;
    Options.ShellHeight = 600;
    // At 2160p each production tab needs more than the old 60 buttons.
    // Switch back to a smaller display too, while the gadgets are attached.
    for (auto size : {SDL_Point{1280,720}, SDL_Point{3840,2160}, SDL_Point{960,600}, SDL_Point{800,600}}) {
        CHECK(!Main_Loop());
        if (size.x == 800) Toggle_Display_Mode(false);
        else CHECK(Change_Display_Mode(size.x, size.y));
        RECT client{};
        CHECK(GetClientRect(MainWindow, &client) && client.right == size.x && client.bottom == size.y);
        CHECK(VisibleRect.Width == size.x && VisibleRect.Height == size.y);
        if (size.y == 2160) CHECK(Map.GetVisibleCameoCount() > 60);
        for (const auto* surface : {VisibleSurface, HiddenSurface}) {
            CHECK(surface && surface->Get_Width() == size.x && surface->Get_Height() == size.y);
        }
        const auto before = ra2::window::presentations();
        CHECK(!Main_Loop() && ra2::window::presentations() > before);
        std::printf("ra2: primary and hidden surfaces now %dx%d\n",size.x,size.y);
    }

    CHECK(SpeedControl::test());
    CHECK(camera_controls() == 0);
    CHECK(message_input() == 0);
    CHECK(electric_bolt_lifetime() == 0);
    // WM_DESTROY prevents any further activation. The original loop must
    // leave its focus wait without advancing the battle or spinning forever.
    CHECK(PostMessageA(MainWindow, WM_ACTIVATEAPP, FALSE, 0));
    Windows_Message_Handler();
    CHECK(MainWindow && !GameInFocus);
    const int frame = Frame;
    CHECK(PostMessageA(MainWindow, WM_CLOSE, 0, 0));
    CHECK(Main_Loop() && !GameActive && !MainWindow && Frame == frame);
    std::puts("ra2: closed while inactive");
    return 0;
}
#endif

int run(int start)
{
    Mission mission;
    if (start) {
        CHECK(Load_Game(start == save_frame ? "turn.sav" : "menu.sav"));
    } else {
        CHECK(Read_Scenario("MISSION.MAP"));
        if (std::getenv("RA2_TEST_CHOICES")) CHECK(check_map_choices() == 0);
    }
    CHECK(Frame == start);
    CHECK(HouseTypes.Count() == 4 && Houses.Count() == 4 && PlayerPtr == Houses[0]);
    CHECK(Units.Count() == 2 && Units[0]->House == PlayerPtr && Units[1]->House == Houses[1]);
    if (start <= save_frame) {
        CHECK(Units[0]->Strength == 120 && Units[1]->Strength == 120);
        CHECK(!Scen->LocalFlags[10].Value && !Scen->GlobalFlags[12].Value);
    } else {
        CHECK(Units[0]->Strength < 120 && Scen->LocalFlags[10].Value && Scen->GlobalFlags[12].Value);
    }
    const auto before = ra2::window::presentations();
    bool moved = false, attacked = false, damaged = false;
    const Cell destination(16, 18);
    CHECK(int(Map[Cell(18, 18)].ITType) == 1);
    TacticalActive = ScenarioActive = true;
    Session.Resume();
    CHECK(Session.Is_In_Game());
    Options.GameSpeed = 0;
    bool tried_menu = false;
    for (int cycle = start; cycle < end_frame; ++cycle) {
        CHECK(Frame == cycle);
        if (Frame == 4) CHECK(click(Units[0]->PositionCoord));
        if (Frame == 10) {
            CHECK(CurrentObject.Count() == 1 && CurrentObject[0] == Units[0]);
            CHECK(click(destination.As_Coord()));
        }
        if (Frame == 15) CHECK(Units[0]->Get_Mission() == MISSION_MOVE);
        if (Frame == 75) CHECK(ra2::events::push_key(SDL_SCANCODE_ESCAPE));
        if (Frame == 145) CHECK(click(Units[0]->PositionCoord, SDL_BUTTON_RIGHT));
        if (Frame == 150) {
            CHECK(Units.Count() == 2 && moved && !CurrentObject.Count());
            CHECK(click(Units[0]->PositionCoord));
        }
        if (Frame == 160) {
            CHECK(CurrentObject.Count() == 1 && CurrentObject[0] == Units[0]);
            CHECK(click(Units[1]->PositionCoord));
        }
        CHECK(!Main_Loop());
        CHECK(Frame == cycle + 1);
        if (SpecialDialog != SDLG_NONE) {
            CHECK(SpecialDialog == SDLG_OPTIONS && !tried_menu && Frame == 76);
            CHECK(start ? MenuDriver(resume).run() : MenuDriver(menu).run());
            CHECK(Frame == 76);
            tried_menu = true;
        }
        if (Frame == save_frame) CHECK(Save_Game("turn.sav", L"Moving vehicle", false));
        if (Frame >= save_frame) trace();
        if (Units.Count() == 2) {
            moved |= Units[0]->PositionCoord.As_Cell() == destination;
            if (Frame >= 160 && Units[0]->Get_Mission() == MISSION_ATTACK &&
                Units[0]->TarCom == Units[1]) attacked = true;
            damaged |= Units[0]->Strength < 120 && Units[1]->Strength < 120;
        }
        if (Frame == 1) CHECK(!Scen->LocalFlags[10].Value && !Scen->GlobalFlags[12].Value);
        if (Frame == 60) CHECK(Scen->LocalFlags[10].Value && Scen->GlobalFlags[12].Value);
    }
    CHECK(ra2::window::presentations() >= before + end_frame - start);
    CHECK(tried_menu == (start < 76));
    CHECK(moved);
    CHECK(attacked);
    CHECK(damaged);
    CHECK(Units.Count() == 1 && Units[0]->Strength > 0 && Units[0]->Strength < 120);
    std::printf("Mission: %d ticks, 4 houses, 2 vehicles, survivor %d HP\n", Frame, Units[0]->Strength);
    return 0;
}
} // namespace

#ifdef RA2_TEST_ENGINE_MENU
int test_startup_cancel(bool key)
{
    // Do not ask a test to read actual media, or to start a game.
    if (CDList.Get_Number_Of_Drives()) return 77;
    escape = key;
    cancelled = false;
    const auto required = CD::Get_Required_Disk();
    CHECK(SetTimer(nullptr, 123, 20, cancel_prompt));
    const int result = ra2::game::check_startup();
    KillTimer(nullptr, 123);
    CHECK(result == 5 && cancelled && !WS_Find_Dialog(269));
    CHECK(!MainWindow && !Scen && !Rule && CD::Get_Required_Disk() == required);
    return 0;
}
#endif

bool exercise_briefing()
{
    const int frame = Frame;
    const bool active = ScenarioActive;
    const int suspended = Session.Suspended;
    if (std::getenv("RA2_TEST_LOAD_ART")) probe_loading_screen();
    briefing_ok = false;
    briefing_ticks = 0;
    briefing_deadline = SDL_GetTicks() + 8000;
    if (!SetTimer(MainWindow, 125, 20, read_briefing)) return false;
    Ingame_Menu_Dialog();
    KillTimer(MainWindow, 125);
    return briefing_ok && Frame == frame && ScenarioActive == active && Session.Suspended == suspended &&
           SpecialDialog == SDLG_NONE && !WS_Find_Dialog(268);
}

bool exercise_paused_menu(bool exit)
{
    return exit ? MenuDriver(leave).run() : MenuDriver(resume).run();
}

bool exercise_mission_menu(bool manage_files)
{
    if (!manage_files) return MenuDriver(menu).run();
    if (CCFileClass(removal_slot).Is_Available() || !Save_Game(removal_slot, L"溪岸&雾港", false))
        return false;
    const int frame = Frame;
    const auto required = CD::Get_Required_Disk();
    const int suspended = Session.Suspended;
    const bool ok = MenuDriver(files).run();
    return ok && !CCFileClass(removal_slot).Is_Available() && Frame == frame &&
           Session.Suspended == suspended && CD::Get_Required_Disk() == required && !WS_Find_Dialog(269);
}

int run_mission_test(MissionMode mode, bool campaign)
{
    Debug_Map = false;
    Session.Type = GAME_NORMAL;
    if (mode == MissionMode::reject) return reject_incomplete();
    Commands commands;
    SpeedControlEnabled = true;
#ifdef RA2_TEST_ENGINE_MENU
    if (mode == MissionMode::exercise && std::getenv("RA2_TEST_DISPLAY")) return display_changes();
    if (mode == MissionMode::engine_menu) {
        return exercise_engine_menu();
    }
#endif
    if (mode == MissionMode::play || mode == MissionMode::exercise) {
        Mission mission;
        return play_test_mission(mode == MissionMode::exercise, campaign);
    }
    const bool menu_save = mode == MissionMode::menu_save;
    const bool resume = mode == MissionMode::resume || menu_save;
    if (run(menu_save ? 76 : resume ? save_frame : 0) || Units.Count() || Houses.Count()) return 1;
    if (!resume && (run(save_frame) || Units.Count() || Houses.Count())) return 1;
    if (!resume && reject_missing_disc()) return 1;
    std::puts("Read_Scenario, triggers, orders and combat, Main_Loop and Load_Game OK");
    return 0;
}
