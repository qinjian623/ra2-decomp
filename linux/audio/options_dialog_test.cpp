// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "components.h"
#include "options_dialog.h"
#include "../native/input_events.h"
#include "../native/screen.h"
#include "globals.h"
#include "goptions.h"
#include "keyboard.h"
#include "msgloop.h"
#include "stringtable.h"
#include "windlg.h"
#include <commctrl.h>

extern bool WindowedMode;
extern KeyboardClass* Keyboard;
extern int DAT_00B1D4C8;
extern void Set_EVA_Index(int);
namespace UI {
HWND BeginDialog(int, DLGPROC, int);
void EndDialog(HWND);
void RegisterComboDropAndNewEditClasses();
}
namespace OwnerDraw { void Display_Dialog(HWND); }

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s (SDL: %s)\n", __FILE__, __LINE__, #expr, SDL_GetError()); \
    std::abort(); } } while (false)

namespace {
using ra2::audio::Kind;
using ra2::audio::Library;
using ra2::audio::OptionsDialog;
constexpr int score = 1327, list = 1328, play = 1329, effect = 1330, shuffle = 1331;
constexpr int repeat = 1332, stop = 1333, speech = 1334;

struct Dialog {
    OptionsDialog options;
    int result = -1;
    HWND window = UI::BeginDialog(OptionsDialog::resource, OptionsDialog::process, 0);

    Dialog()
    {
        CHECK(window);
        SetWindowLongA(window, DWL_USER, LONG(&result));
        CHECK(options.populate(window));
        OwnerDraw::Display_Dialog(window);
        CHECK(ra2::window::repaint());
    }
    ~Dialog() { UI::EndDialog(window); }

    HWND item(int id) const { return GetDlgItem(window, id); }
    bool enabled(int id) const { return IsWindowEnabled(item(id)); }
    int value(int id, int message = TBM_GETPOS) const
    {
        return SendDlgItemMessageA(window, id, message, 0, 0);
    }
    void check_label(int row, const char* expected) const
    {
        char text[80]{};
        const auto length = SendMessageA(item(list), LB_GETTEXTLEN, row, 0);
        CHECK(length > 0 && length < int(sizeof(text)));
        CHECK(SendMessageA(item(list), LB_GETTEXT, row, LPARAM(text)) == length);
        CHECK(!std::strcmp(text, expected));
    }
    void pump()
    {
        Windows_Message_Handler();
        options.poll();
    }
    void click(int id)
    {
        CHECK(enabled(id));
        RECT rect{};
        CHECK(GetClientRect(item(id), &rect));
        POINT pos{rect.right / 2, rect.bottom / 2};
        CHECK(ClientToScreen(item(id), &pos));
        CHECK(ScreenToClient(MainWindow, &pos));
        CHECK(ra2::events::push_click(pos));
        pump();
    }
    void key(int id, SDL_Scancode code)
    {
        SetFocus(item(id));
        CHECK(ra2::events::push_key(code));
        pump();
    }
};

void sliders(Dialog& dialog)
{
    CHECK(dialog.value(score) == 47 && dialog.value(effect) == 65 && dialog.value(speech) == 32);
    dialog.click(score);
    CHECK(dialog.value(score) == 50 && Options.ScoreVolume == .5f);
    dialog.key(effect, SDL_SCANCODE_HOME);
    dialog.key(speech, SDL_SCANCODE_END);
    CHECK(Options.SoundVolume == 0.f && Options.VoiceVolume == 1.f);
    dialog.key(effect, SDL_SCANCODE_RIGHT);
    CHECK(dialog.value(effect) == 1 && Options.SoundVolume == .01f);
}

void preview(Dialog& dialog, Library& audio)
{
    CHECK(dialog.value(list, LB_GETCOUNT) == 2 && dialog.value(list, LB_GETCURSEL) == 0);
    dialog.check_label(1, "测试曲目  [0:02]");
    CHECK(!dialog.enabled(stop) && dialog.enabled(play));
    dialog.key(list, SDL_SCANCODE_RETURN);
    CHECK(audio.playing(Kind::music) && dialog.enabled(stop));
    dialog.click(OptionsDialog::previous);
    CHECK(dialog.value(list, LB_GETCURSEL) == 1 && audio.playing(Kind::music));
    dialog.click(OptionsDialog::next);
    CHECK(dialog.value(list, LB_GETCURSEL) == 0 && audio.playing(Kind::music));
    dialog.click(repeat);
    CHECK(dialog.value(repeat, BM_GETCHECK) && !dialog.value(shuffle, BM_GETCHECK));
    dialog.click(shuffle);
    CHECK(!dialog.value(repeat, BM_GETCHECK) && dialog.value(shuffle, BM_GETCHECK));
    // Let a two-second synthetic track end naturally. Shuffle must choose
    // a different track, independently of the simulation's random state.
    auto end = SDL_GetTicks() + 6000;
    while (dialog.value(list, LB_GETCURSEL) == 0 && SDL_GetTicks() < end) {
        SDL_Delay(8);
        dialog.pump();
    }
    CHECK(dialog.value(list, LB_GETCURSEL) == 1 && audio.playing(Kind::music));
    dialog.click(repeat);
    audio.stop(Kind::music);
    dialog.pump();
    CHECK(dialog.value(list, LB_GETCURSEL) == 1 && audio.playing(Kind::music));
    dialog.click(OptionsDialog::voice);
    CHECK(!audio.playing(Kind::music) && !dialog.enabled(shuffle) && !dialog.enabled(repeat));
    CHECK(dialog.value(list, LB_GETCOUNT) == 3);
    Set_EVA_Index(1);
    dialog.click(play);
    CHECK(audio.playing(Kind::voice) && DAT_00B1D4C8 == 0);
    dialog.click(stop);
    CHECK(!audio.playing(Kind::voice) && !dialog.enabled(stop) && DAT_00B1D4C8 == 1);
    dialog.click(play);
    end = SDL_GetTicks() + 6000;
    while (dialog.enabled(stop) && SDL_GetTicks() < end) {
        SDL_Delay(8);
        dialog.pump();
    }
    CHECK(!audio.playing(Kind::voice) && !dialog.enabled(stop) && DAT_00B1D4C8 == 1);
    Set_EVA_Index(0);
    dialog.click(OptionsDialog::sound);
    CHECK(dialog.value(list, LB_GETCOUNT) == 2);
    SendMessageA(dialog.window, WM_COMMAND, MAKEWPARAM(list, LBN_DBLCLK), LPARAM(dialog.item(list)));
    CHECK(audio.playing(Kind::sound));
}

void exercise(bool full, bool classic)
{
    ra2::game::Screen screen(800, 600);
    CHECK(screen.draw([](ra2::pixels::Canvas c) { c.box(0, 0, 800, 600, 0); }));
    Library audio;
    if (classic) {
        Dialog dialog;
        CHECK(!dialog.enabled(OptionsDialog::music) && dialog.enabled(OptionsDialog::voice));
        CHECK(dialog.value(list, LB_GETCOUNT) == 2);
        dialog.check_label(0, "Allied / ClassicEVA");
        dialog.check_label(1, "Russian / ClassicEVA");
        dialog.key(list, SDL_SCANCODE_RETURN);
        CHECK(audio.playing(Kind::voice) && DAT_00B1D4C8 == 0);
        dialog.click(OptionsDialog::sound);
        CHECK(!audio.playing(Kind::voice) && dialog.value(list, LB_GETCOUNT) == 1);
        dialog.check_label(0, "ClassicFX");
        dialog.click(play);
        CHECK(audio.playing(Kind::sound));
        dialog.click(IDCANCEL);
        CHECK(dialog.result == 18 && !dialog.options.applied && !audio.playing(Kind::sound));
        return;
    }
    CHECK((Library::current() == &audio) && (audio.items().size() == (full ? 7 : 0)));
    if (full) CHECK(audio.items()[0].title.empty() && audio.items()[0].seconds == 2);
    audio.volume(Kind::music, .473f);
    audio.volume(Kind::sound, .65f);
    audio.volume(Kind::voice, .32f);
    Options.Set_Shuffle(false);
    Options.Set_Repeat(false);
    {
        Dialog dialog;
        sliders(dialog);
        if (full) preview(dialog, audio);
        else {
            CHECK(!dialog.enabled(list) && !dialog.enabled(play));
            CHECK(!dialog.enabled(OptionsDialog::next) && !dialog.enabled(OptionsDialog::music));
        }
        dialog.key(score, SDL_SCANCODE_ESCAPE);
        CHECK(dialog.result == 18 && !dialog.options.applied);
        CHECK(!audio.playing(Kind::sound));
        CHECK(Options.ScoreVolume == .473f && Options.SoundVolume == .65f && Options.VoiceVolume == .32f);
        CHECK(!Options.IsScoreShuffle && !Options.IsScoreRepeat);
    }
    {
        Dialog dialog;
        sliders(dialog);
        if (full) {
            dialog.click(repeat);
            dialog.click(play);
        }
        dialog.click(OptionsDialog::save);
        CHECK(dialog.result == 18 && dialog.options.applied && !audio.playing(Kind::music));
    }
    CHECK(Options.ScoreVolume == .5f && Options.SoundVolume == .01f && Options.VoiceVolume == 1.f);
    CHECK(Options.IsScoreRepeat == full && !Options.IsScoreShuffle);
    {
        Dialog dialog;
        CHECK(dialog.value(score) == 50 && dialog.value(effect) == 1 && dialog.value(speech) == 100);
        CHECK(bool(dialog.value(repeat, BM_GETCHECK)) == full);
        dialog.key(score, SDL_SCANCODE_HOME);
        CHECK(Options.ScoreVolume == 0.f);
        dialog.click(IDCANCEL);
        CHECK(dialog.result == 18 && !dialog.options.applied && Options.ScoreVolume == .5f);
    }
    {
        Dialog dialog;
        dialog.key(score, SDL_SCANCODE_HOME);
        CHECK(Options.ScoreVolume == 0.f);
        // Simulate leaving the menu without an explicit accept or cancel.
    }
    CHECK(Options.ScoreVolume == .5f && !g_DialogCount);
}
} // namespace

int main(int argc, char** argv)
{
    CHECK(argc == 2);
    ra2::EngineComponents components;
    CHECK(ra2::window::initialize());
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    WindowedMode = GameInFocus = true;
    Create_Main_Window(ProgramInstance, SW_SHOWNORMAL, 800, 600);
    CHECK(MainWindow);
    UI::RegisterComboDropAndNewEditClasses();
    const bool full = std::strcmp(argv[1], "full") == 0;
    if (full) CHECK(StringTable::LoadFile("local.str"));
    exercise(full, !std::strcmp(argv[1], "old-both"));
    if (full) StringTable::Unload();
    DestroyWindow(MainWindow);
    Keyboard = nullptr;
    ra2::window::shutdown();
    std::printf("audio dialog (%s): sliders, keyboard, playback, cancel and apply passed\n", argv[1]);
}
