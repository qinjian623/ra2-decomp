// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the engine's Select_Game dialogs, independently of the Linux menu.
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <algorithm>
#include <array>
#include <strings.h>
#include <tuple>
#include "always.h"
#include "globals.h"
#include "_rules.h"
#include "rules.h"
#include "house.h"
#include "houstype.h"
#include "geometry.h"
#include "campaign.h"
#include "conquer.h"
#include "ccfile.h"
#include "skirmish_random.h"
#include "ccini.h"
#include "command.h"
#include "goptions.h"
#include "shortcuts.h"
#include "init.h"
#include "input_events.h"
#include "engine_session.h"
#include "movieunlock.h"
#include "misc.h"
#include "mplayer.h"
#include "multiplayer.h"
#include "mapgen.h"
#include "netshare.h"
#include "xsurface.h"
#include "player_name.h"
#include "scenario.h"
#include "scheme.h"
#include "session.h"
#include "stringtable.h"
#include "windlg.h"
#include <commctrl.h>

extern int MessageLoopCount;
bool exercise_setup_dialog();
extern int CampaignHoverID;  // hovered campaign icon ID
extern HWND CampaignPressedButton; // pressed campaign icon

void Init_Game_Modes();
void Free_Game_Modes();
bool Skirmish_Mode_Dialog();
bool Prepare_LAN_Host_Map();
int __fastcall Dialog_Box(int, DLGPROC, bool);
BOOL CALLBACK Movie_List_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);

namespace {
enum { mode_row = -1, stop_key = -2, undo_key = -3, undo_reset = -4, undo_options = -5, escape = -6,
       select_first = -7, enter_selection = -8, double_click_first = -9,
       select_second = -10, no_map = -11, disabled_map = -12,
       tab_to_modes = -13, tab_to_maps = -14, last_map = -15,
       disabled_apply = -16, enter_options = -17,
       open_drop = -18, scroll_drop = -19, limit_drop = -20, cancel_drop = -21,
       reopen_drop = -22, alt_escape = -23, check_drop = -24,
       keys_open = -25, keys_move = -26, keys_enter = -27, keys_back = -28,
       keys_restore = -29, keys_check = -30,
       blur_open = -31, blur_drop = -32, blur_check = -33,
       voice_home = -34, voice_hold = -35, voice_blur = -36, voice_end = -37, voice_check = -38,
       campaign_press = -39, campaign_blur = -40, campaign_resume = -41, campaign_release = -42,
       campaign_shift = -43, campaign_drag = -44, campaign_return = -45, campaign_check = -46,
       no_modes = -47, unmatched_modes = -48, sparse_mode = -49, restore_mode = -50, default_modes = -51,
       enter_exact_name = -52, enter_long_name = -53, page_enter = -54, play_default = -55 };
struct Step { int dialog, button; };
constexpr Step route[] = {
    {297,select_first}, {297,enter_selection}, {297,select_first}, {297,double_click_first},
    {226,page_enter}, {226,1670}, {257,page_enter}, {257,1678}, {297,1670}, {257,1670},
    {226,1670}, {257,play_default}, {297,escape}, {257,escape},
    {226,1667}, {256,page_enter}, {256,1672}, {148,page_enter},
    {148,campaign_press}, {148,campaign_blur}, {148,campaign_resume}, {148,campaign_release},
    {148,campaign_shift}, {148,campaign_drag}, {148,campaign_return}, {148,campaign_check},
    {148,escape}, {256,escape},
    // Change the options, cancel a binding and a reset, then discard all previews.
    {226,1372}, {213,1322}, {213,1323}, {213,1295}, {213,1537}, {213,1538}, {213,1540},
    {213,1327}, {213,1330}, {213,1334},
    {213,open_drop}, {213,scroll_drop}, {213,limit_drop}, {213,cancel_drop},
    {213,reopen_drop}, {213,alt_escape}, {213,check_drop},
    {213,keys_open}, {213,keys_move}, {213,keys_enter}, {213,keys_back}, {213,keys_restore}, {213,keys_check},
    {213,blur_open}, {213,blur_drop}, {213,blur_check},
    {213,voice_home}, {213,voice_hold}, {213,voice_blur}, {213,voice_end}, {213,voice_check},
    {213,1773}, {213,mode_row},
    {213,1486}, {163,stop_key}, {163,1231}, {163,undo_key},
    {213,1486}, {163,1232}, {163,undo_reset}, {213,undo_options},
    // Apply the same edits and load the two files again before leaving the menu.
    {226,1372}, {213,1322}, {213,1323}, {213,1295}, {213,1537}, {213,1538}, {213,1540},
    {213,1327}, {213,1330}, {213,1334}, {213,1773}, {213,mode_row},
    {213,1486}, {163,stop_key}, {163,1231}, {163,1670},
    {213,1485}, {215,IDCANCEL},                      // network settings
    {213,disabled_apply}, {213,enter_options},       // Enter on the voice slider
    {226,1372}, {213,1670},                         // keep the original mouse path
    {226,1667}, {256,1672}, {148,1770}, {269,1472},   // campaign, cancel disc request
    {226,1667}, {256,no_modes}, {206,1454},         // no modes, then no compatible maps
    {256,unmatched_modes}, {206,1454},
    {256,sparse_mode}, {258,enter_exact_name}, {258,escape},   // only mode 7 allows the second map
    {256,restore_mode}, {258,enter_long_name}, {258,escape},  // keep the saved mode, map and name
    {256,default_modes}, {258,escape},               // Back in Skirmish is button 1472
    {256,1401}, {258,1450}, {107,1472},              // cancel with the mouse
    {258,1450}, {107,no_map}, {107,select_first}, {107,tab_to_modes}, {107,tab_to_maps}, {107,last_map},
    {107,disabled_map}, {107,enter_selection},
    {258,1450}, {107,select_first}, {107,double_click_first},
    {258,1450}, {107,select_second}, {107,escape},    // discard a preview
    {258,1559}, {269,1472}, {258,1472}, {256,1670},   // start, cancel and back
    {226,1006}, {288,1454},                          // quit and confirm
};
std::size_t next;
Uint64 deadline;

[[noreturn]] void fail(const char* reason)
{
    std::fprintf(stderr, "engine menu: step %zu in dialog %d: %s\n",next,WS_Top_Window_ID(),reason);
    std::abort();
}

void check_keys(int stop)
{
    ra2::game::Bindings expected{{VK_ESCAPE,"Options"}, {VK_SPACE,"CenterOnRadarEvent"},
                                 {VK_DELETE,"Delete"}, {stop,"StopObject"}};
    if (stop != 'K') expected['G'] = "GuardObject";
    if (ra2::game::Shortcuts::capture() != expected) fail("wrong key bindings");
}

void check_options(bool edited)
{
    auto current = std::make_tuple(Options.ScreenWidth, Options.ScreenHeight, Options.ScrollRate,
        Options.DetailLevel, Options.Difficulty, Options.ActionLines, Options.ToolTips, Options.ShowHidden,
        Options.ScoreVolume, Options.SoundVolume, Options.VoiceVolume);
    auto expected = edited ? std::make_tuple(1024,768,0,0,2,false,false,true,0.f,1.f,1.f) :
                             std::make_tuple(800,600,3,2,1,true,true,false,.4f,.7f,.7f);
    if (current != expected) fail(edited ? "options not applied" : "options not restored");
}

void reload_options()
{
    check_keys('J');
    if (!Init_Hotkeys(true)) fail("missing default keyboard");
    check_keys('K');
    if (!Init_Hotkeys()) fail("missing saved keyboard");
    check_keys('J');
    CCFileClass settings("RA2MD.INI");
    ConfigINI.Clear();
    if (!ConfigINI.Load(settings,false)) fail("missing main settings");
    Options.ScreenWidth = 800;
    Options.Load_Settings();
    check_options(true);
}

void type_shortcut(HWND dialog)
{
    HWND list = GetDlgItem(dialog,1224);
    const int count = SendMessageA(list,LB_GETCOUNT,0,0);
    if (count < 2) fail("not enough commands for list navigation");
    SetFocus(list);
    SendMessageA(list,WM_KEYDOWN,VK_END,1);
    const int top = SendMessageA(list,LB_GETTOPINDEX,0,0);
    if (SendMessageA(list,LB_GETCURSEL,0,0) != count-1) fail("End did not select the last command");
    SendMessageA(list,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
    if (SendMessageA(list,LB_GETTOPINDEX,0,0) != std::max(0,top-3)) fail("command list did not scroll");
    for (int i = 0; i < count; ++i) {
        auto cmd = reinterpret_cast<const CommandClass*>(SendMessageA(list,LB_GETITEMDATA,i,0));
        if (!cmd || strcasecmp(cmd->Get_Unique_Name(),"StopObject")) continue;
        // Let the arrow select the actual command and notify the hotkey
        // dialog. Sending LBN_SELCHANGE here would mask a stale selection.
        SendMessageA(list,LB_SETCURSEL,i ? i-1 : 1,0);
        SetFocus(list);
        SendMessageA(list,WM_KEYDOWN,i ? VK_DOWN : VK_UP,1);
        if (SendMessageA(list,LB_GETCURSEL,0,0) != i || GetFocus() != GetDlgItem(dialog,1229) ||
            !ra2::events::push_key(SDL_SCANCODE_J))
            fail("could not type hotkey");
        return;
    }
    fail("no stop command");
}

void choose_opponent(HWND dialog)
{
    HWND difficulty = GetDlgItem(dialog,1291);
    HWND start = GetDlgItem(dialog,0x6a4);
    if (!difficulty || !start || !IsWindowEnabled(difficulty)) fail("missing skirmish controls");
    SetFocus(difficulty);
    // Read the selection through the game's subclass. The parent must
    // enable the AI's start selector without a synthetic CBN_SELCHANGE.
    auto check = [&](int row, int level) {
        const int selected = SendMessageA(difficulty,CB_GETCURSEL,0,0);
        if (selected != row || SendMessageA(difficulty,CB_GETITEMDATA,selected,0) != level)
            fail("skirmish AI selection did not follow the keyboard or wheel");
        if (bool(IsWindowEnabled(start)) != (level != -1))
            fail("skirmish AI start selector did not follow the difficulty");
    };
    SendMessageA(difficulty,WM_KEYDOWN,VK_HOME,1);
    check(0,-1);
    SendMessageA(difficulty,WM_KEYDOWN,VK_DOWN,1);
    check(1,2);
    SendMessageA(difficulty,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);
    check(2,1);
    SendMessageA(difficulty,WM_KEYDOWN,VK_END,1);
    check(3,0);
}

struct PlayerName { const char* utf8; const wchar_t* wide; };
constexpr PlayerName match_name{"桥𠀀北",L"桥𠀀北"};
constexpr PlayerName exact_name{"桥𠀀北青石站",L"桥𠀀北青石站"};
constexpr PlayerName long_name{"青山绿水长桥𠀀",L"青山绿水长桥𠀀"};
constexpr PlayerName clipped_name{"青山绿水长桥",L"青山绿水长桥"};
static_assert(sizeof("桥𠀀北青石站") == sizeof(Session.Handle));
static_assert(sizeof("青山绿水长桥") == sizeof(Session.Handle) - 1);

void check_player_name_conversions()
{
    // Game callbacks may need both converted names in the same comparison.
    const auto* a = ra2::player::bytes(match_name.wide);
    const auto* b = ra2::player::bytes(exact_name.wide);
    const auto* c = ra2::player::bytes(long_name.wide);
    const auto* empty = ra2::player::bytes(nullptr);
    if (std::strcmp(a,match_name.utf8) || std::strcmp(b,exact_name.utf8) ||
        std::strcmp(c,clipped_name.utf8) || *empty)
        fail("player name conversion overwrote or split a name");
    char exact[8] = ".......", short_buffer[7] = "......";
    ra2::player::copy(exact,match_name.wide);
    ra2::player::copy(short_buffer,match_name.wide);
    if (std::strncmp(exact,"桥𠀀",sizeof(exact)) || std::strncmp(short_buffer,"桥",sizeof(short_buffer)))
        fail("player name did not end at a UTF-8 character boundary");
    if (wcscmp(Narrow_To_Wide(a),match_name.wide) || wcscmp(Narrow_To_Wide("Ren\xe9"),L"René"))
        fail("wrong UTF-8 or legacy player name");
}

void check_saved_name(CCINIClass& config, PlayerName expected)
{
    wchar_t name[32]{};
    config.Get_UnicodeString("MultiPlayer","Handle",L"",name,std::size(name));
    if (wcscmp(name,expected.wide)) fail("wrong wide skirmish name in RA2MD.INI");
    if (std::strncmp(Session.Handle,expected.utf8,sizeof(Session.Handle)))
        fail("wrong UTF-8 skirmish handle after saving");
}

void skirmish_modes(int action)
{
    if (action == restore_mode || action == default_modes) {
        CCFileClass settings("RA2MD.INI");
        ConfigINI.Clear();
        if (!ConfigINI.Load(settings,false)) fail("could not reload skirmish settings");
        check_saved_name(ConfigINI,action == restore_mode ? exact_name : clipped_name);
        Session.Handle[0] = 0; // Require the next dialog to read its name from the saved file.
    }
    // Change only the test's in-memory mode list, leaving the generated MIX intact.
    if (action == no_modes || action == default_modes) {
        Session.MPGameMode = nullptr;
        if (action == no_modes) {
            Free_Game_Modes();
            Session.Read_MultiPlayer_Settings();
            if (Session.MPGameMode) fail("unexpected mode when no modes are installed");
        }
        else {
            Init_Game_Modes();
            ConfigINI.Clear("Skirmish");
            ConfigINI.Clear("MultiPlayer", "GameMode");
        }
    } else if (action == unmatched_modes) {
        Init_Game_Modes();
        auto* first = MultiplayerGameMode::Get(0);
        auto* second = MultiplayerGameMode::Get(1);
        if (!first || !second) fail("missing generated game modes");
        first->MapFilter = "unavailable";
        second->MapFilter = "unavailable";
        second->MPModeIndex = 7;
        ConfigINI.Put_Int("Skirmish", "GameMode", 0);
        ConfigINI.Put_Int("Skirmish", "ScenIndex", 0);
    } else if (action == sparse_mode) {
        auto* mode = MultiplayerGameMode::Get(7);
        if (!mode) fail("sparse game mode missing");
        mode->MapFilter = "river";
        // A name imported from another installation can fit in 19 UTF-16
        // units yet exceed the 19 bytes available in Session.Handle.
        ConfigINI.Put_UnicodeString("MultiPlayer","Handle",long_name.wide);
    } else if (action == restore_mode) {
        if (ConfigINI.Get_Int("Skirmish","GameMode",-1) != 7 ||
            ConfigINI.Get_Int("Skirmish","ScenIndex",-1) != 1) fail("wrong saved skirmish mode or map");
        auto* first = MultiplayerGameMode::Get(0);
        if (!first) fail("first mode missing while restoring the saved mode");
        first->MapFilter = "ffa";
        Session.Skirmish.MPGameMode = Session.Skirmish.ScenIndex = 0;
    }
}

void click(HWND control, int button, HWND dialog)
{
    RECT r{};
    if (!GetWindowRect(control,&r)) fail("missing control bounds");
    POINT p{(r.left+r.right)/2,(r.top+r.bottom)/2};
    switch (button) {
    case 1322: case 1295: case 1330: case 1334: case 1773: p.x = r.right-6; break;
    case 1323: case 1327: p.x = r.left+6; break;
    case 1537: case 1538: case 1540: p.x = r.left+8; break;
    case mode_row: {
        const int row = SendDlgItemMessageA(dialog,1773,CB_GETITEMHEIGHT,0,0);
        if (row < 1 || r.bottom-r.top < 3*row) fail("collapsed resolution list");
        p.y = r.top + 2*row + row/2;
        break;
    }
    }
    if (!ScreenToClient(MainWindow,&p) || !ra2::events::push_click(SDL_Point{p.x,p.y}))
        fail("could not click control");
}

SDL_WindowID sdl_window_id()
{
    int count = 0;
    auto windows = SDL_GetWindows(&count);
    const SDL_WindowID id = windows && count == 1 ? SDL_GetWindowID(windows[0]) : 0;
    SDL_free(windows);
    if (!id) fail("missing SDL window");
    return id;
}

void type_player_name(HWND dialog, PlayerName name)
{
    const HWND edit = GetDlgItem(dialog,0x6a0);
    if (!edit || !IsWindowVisible(edit) || !IsWindowEnabled(edit)) fail("missing player name edit");
    SetFocus(edit);
    SendMessageA(edit,EM_SETSEL,0,-1);
    SDL_Event event{};
    event.type = SDL_EVENT_TEXT_INPUT;
    event.text.windowID = sdl_window_id();
    event.text.text = name.utf8;
    if (GetFocus() != edit || !SDL_TextInputActive(SDL_GetWindowFromID(event.text.windowID)) ||
        !SDL_PushEvent(&event)) fail("could not type the player name");
}

void check_name_edit(HWND dialog, PlayerName expected)
{
    wchar_t name[32]{};
    SendDlgItemMessageA(dialog,0x6a0,0x4b3,std::size(name),LPARAM(name));
    if (wcscmp(name,expected.wide)) fail("wrong text in skirmish name edit");
}

HWND captured_dropdown(HWND dialog)
{
    char name[32]{};
    HWND drop = GetCapture();
    if (!GetClassNameA(drop,name,sizeof(name)) || strcasecmp(name,"ComboDropWin") || GetParent(drop) != dialog)
        fail("original combo popup did not capture the mouse");
    return drop;
}

void switch_away_and_back()
{
    SDL_Event event{};
    event.window.windowID = sdl_window_id();
    for (auto type : {SDL_EVENT_WINDOW_FOCUS_LOST,SDL_EVENT_WINDOW_FOCUS_GAINED}) {
        event.type = type;
        if (!SDL_PushEvent(&event)) fail("could not switch window focus");
    }
}

// The icon is a static child. The parent dialog handles both hover and capture.
// Each step runs on a separate timer tick so queued SDL events have been handled.
void exercise_campaign(HWND dialog, int action)
{
    static POINT original;
    const HWND icon = GetDlgItem(dialog,1770);
    RECT rect{};
    if (!icon || !GetWindowRect(icon,&rect) || rect.right - rect.left < 10)
        fail("missing campaign icon");
    const int mid = (rect.left + rect.right) / 2;
    const int y = (rect.top + rect.bottom) / 2;
    auto pointer = [&](SDL_EventType type, int x) {
        POINT p{x,y};
        float px, py;
        if (!ScreenToClient(MainWindow,&p) || !ra2::window::to_window(p.x,p.y,&px,&py))
            fail("cannot locate campaign icon");
        SDL_Event event{};
        event.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            event.motion.windowID = sdl_window_id();
            event.motion.x = px;
            event.motion.y = py;
        } else {
            event.button.windowID = sdl_window_id();
            event.button.button = SDL_BUTTON_LEFT;
            event.button.clicks = 1;
            event.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button.x = px;
            event.button.y = py;
        }
        if (!SDL_PushEvent(&event)) fail("cannot send campaign mouse input");
    };
    auto move = [&](int x) {
        if (!SetWindowPos(dialog,nullptr,x,original.y,0,0,
                          SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW))
            fail("cannot move campaign dialog");
    };
    switch (action) {
    case campaign_press:
        pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,mid);
        break;
    case campaign_blur:
        if (GetCapture() != dialog || CampaignPressedButton != icon) fail("campaign press did not capture");
        switch_away_and_back();
        break;
    case campaign_resume:
        if (GetCapture() || CampaignPressedButton) fail("campaign press survived focus loss");
        pointer(SDL_EVENT_MOUSE_MOTION,mid);
        break;
    case campaign_release: {
        if (CampaignHoverID != 1770) fail("campaign hover did not resume");
        // SDL filters unmatched releases. Exercise the dialog procedure directly.
        POINT p{mid,y};
        if (!ScreenToClient(dialog,&p)) fail("cannot locate campaign release");
        SendMessageA(dialog,WM_LBUTTONUP,0,MAKELPARAM(p.x,p.y));
        break;
    }
    case campaign_shift: {
        // This step must still be in dialog 148. A stray release must not select.
        original = {};
        if (!ClientToScreen(dialog,&original) ||
            (GetParent(dialog) && !ScreenToClient(GetParent(dialog),&original)))
            fail("cannot locate campaign dialog");
        const auto left = rect.left;
        move(original.x + 32);
        if (!GetWindowRect(icon,&rect) || rect.left != left + 32)
            fail("campaign icon did not follow its dialog");
        // Four pixels into the shifted icon. Subtracting the dialog origin
        // twice would hit a point to its left.
        pointer(SDL_EVENT_MOUSE_BUTTON_DOWN,rect.left + 4);
        break;
    }
    case campaign_drag:
        if (GetCapture() != dialog || CampaignPressedButton != icon) fail("shifted campaign press missed");
        // A second origin subtraction on release would select this icon.
        pointer(SDL_EVENT_MOUSE_MOTION,rect.right + 4);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP,rect.right + 4);
        break;
    case campaign_return:
        if (GetCapture() || CampaignPressedButton || CampaignHoverID == 1770)
            fail("campaign icon stayed active after drag-out");
        pointer(SDL_EVENT_MOUSE_MOTION,rect.left + 4);
        break;
    case campaign_check:
        if (CampaignHoverID != 1770) fail("shifted campaign hover missed");
        move(original.x);
        break;
    }
}

// Use the original options dialog, including its separate ComboDropWin
// and scrollbar. Check the effects of SDL events on the next timer tick.
void exercise_dropdown(HWND dialog, int action)
{
    static int original_count, selected, volume, last;
    static HWND drop;
    const auto combo = GetDlgItem(dialog,1773);
    const auto voice = GetDlgItem(dialog,1334);
    auto rows = [&] { return int(SendMessageA(combo,CB_GETCOUNT,0,0)); };
    if (action == open_drop) {
        original_count = rows();
        selected = SendMessageA(combo,CB_GETCURSEL,0,0);
        volume = SendMessageA(voice,TBM_GETPOS,0,0);
        if (original_count < 3 || selected < 0) fail("missing resolution choices");
        // Some installations list only a few modes. Append temporary rows
        // through the engine's narrow-string add message, then remove them.
        for (int i = original_count; i < 24; ++i)
            if (SendMessageA(combo,0x4bc,0,LPARAM("ZZ test mode")) != i) fail("could not extend mode list");
        click(combo,1773,dialog);
        return;
    }
    if (SendMessageA(combo,CB_GETCURSEL,0,0) != selected || SendMessageA(voice,TBM_GETPOS,0,0) != volume)
        fail("dropdown changed the selection or a background control");
    if (action == reopen_drop || action == check_drop) {
        if (GetCapture() || IsWindow(drop)) fail("Esc left the popup open");
        if (action == reopen_drop) click(combo,1773,dialog);
        else {
            for (int i = rows()-1; i >= original_count; --i)
                if (SendMessageA(combo,CB_DELETESTRING,i,0) == CB_ERR) fail("cannot remove temporary mode");
        }
        return;
    }
    drop = captured_dropdown(dialog);
    auto wheel = [&](int delta) {
        // Place the physical pointer over the voice slider on purpose.
        RECT rect{};
        if (!GetWindowRect(voice,&rect)) fail("missing voice slider");
        POINT pt{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
        SDL_Event e{};
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.y = float(delta);
        e.wheel.windowID = sdl_window_id();
        if (!ScreenToClient(MainWindow,&pt) ||
            !ra2::window::to_window(pt.x,pt.y,&e.wheel.mouse_x,&e.wheel.mouse_y) || !SDL_PushEvent(&e))
            fail("cannot send popup wheel input");
    };
    const int top = SendMessageA(drop,CB_GETTOPINDEX,0,0);
    if (action == scroll_drop) {
        RECT rect{};
        const int row = SendMessageA(combo,CB_GETITEMHEIGHT,0,0);
        if (top || row <= 0 || !GetClientRect(drop,&rect)) fail("invalid popup geometry");
        last = rows() - (rect.bottom-rect.top)/row;
        if (last < 3) fail("no scrollable resolution list");
        wheel(1);
        wheel(-1);
        return;
    }
    if (action == limit_drop) {
        if (top != 3) fail("wheel did not scroll the engine popup");
        SendMessageA(drop,CB_SETTOPINDEX,last-1,0);
        wheel(-2);
        return;
    }
    if (action == cancel_drop) {
        if (top != last) fail("popup scrolled past its last row");
        SendMessageA(drop,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
        if (SendMessageA(drop,CB_GETTOPINDEX,0,0) != last-3) fail("wheel did not scroll back");
        auto navigate = [&](WPARAM key) {
            SendMessageA(drop,WM_KEYDOWN,key,0);
            return int(SendMessageA(drop,CB_GETTOPINDEX,0,0));
        };
        if (navigate(VK_END) != last || navigate(VK_PRIOR) >= last ||
            navigate(VK_NEXT) != last || navigate(VK_HOME) != 0)
            fail("popup did not scroll with the highlighted item");
    }
    using ra2::events::push_key_state;
    const bool alt = action == alt_escape;
    SDL_Event repeat{};
    repeat.type = SDL_EVENT_KEY_DOWN;
    repeat.key.down = repeat.key.repeat = true;
    repeat.key.scancode = SDL_SCANCODE_ESCAPE;
    if ((alt && !push_key_state(SDL_SCANCODE_LALT,true,SDL_KMOD_ALT)) ||
        !push_key_state(SDL_SCANCODE_ESCAPE,true,alt ? SDL_KMOD_ALT : 0) ||
        (alt && !push_key_state(SDL_SCANCODE_LALT,false)) ||
        !SDL_PushEvent(&repeat) || !push_key_state(SDL_SCANCODE_ESCAPE,false))
        fail("could not send Esc to popup");
}

// All temporary resolution rows have been removed. Exercise both arrow
// directions on real choices with the slider, not the combo, focused.
void exercise_drop_keys(HWND dialog, int action)
{
    static HWND drop;
    static int original, target, volume;
    const auto combo = GetDlgItem(dialog,1773);
    const auto voice = GetDlgItem(dialog,1334);
    const int selected = SendMessageA(combo,CB_GETCURSEL,0,0);
    const int position = SendMessageA(voice,TBM_GETPOS,0,0);
    if (action == keys_open || action == blur_open) {
        const int count = SendMessageA(combo,CB_GETCOUNT,0,0);
        if (count < 2 || selected < 0 || selected >= count) fail("no adjacent resolution");
        original = selected;
        target = selected + (selected + 1 < count ? 1 : -1);
        volume = position;
        SetFocus(voice);
        click(combo,1773,dialog);
        return;
    }
    if (position != volume) fail("popup keys reached the voice slider");
    if (selected != ((action == keys_back || action == keys_restore) ? target : original))
        fail("resolution changed too early or Enter did not select the highlighted mode");
    using ra2::events::push_key;
    switch (action) {
    case keys_move:
        drop = captured_dropdown(dialog);
        if (!push_key(target > original ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP)) fail("cannot move in popup");
        break;
    case keys_enter: {
        // Do not let key repeat accept the whole dialog once the popup closes.
        using ra2::events::push_key_state;
        SDL_Event repeat{};
        repeat.type = SDL_EVENT_KEY_DOWN;
        repeat.key.down = repeat.key.repeat = true;
        repeat.key.scancode = SDL_SCANCODE_RETURN;
        if (captured_dropdown(dialog) != drop || !push_key_state(SDL_SCANCODE_RETURN,true) ||
            !SDL_PushEvent(&repeat) || !push_key_state(SDL_SCANCODE_RETURN,false))
            fail("cannot accept popup");
        break;
    }
    case keys_back: case keys_check:
        if (GetCapture() || IsWindow(drop)) fail("Enter left resolution popup open");
        if (action == keys_back) click(combo,1773,dialog);
        break;
    case keys_restore:
        drop = captured_dropdown(dialog);
        if (!push_key(target > original ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN) ||
            !push_key(SDL_SCANCODE_RETURN)) fail("cannot restore original resolution");
        break;
    case blur_drop:
        drop = captured_dropdown(dialog);
        SurfacesRestored = false;
        switch_away_and_back();
        break;
    case blur_check:
        if (GetCapture() || IsWindow(drop)) fail("focus loss left resolution popup open");
        if (SurfacesRestored) fail("focus change would erase options with the title background");
        ValidateRect(dialog, nullptr);
        SendMessageA(MainWindow, WM_PAINT, 0, 0);
        if (!GetUpdateRect(dialog, nullptr, FALSE)) fail("expose did not repaint options");
        break;
    }
}

void exercise_voice_drag(HWND dialog, int action)
{
    static int original, minimum;
    const auto voice = GetDlgItem(dialog,1334);
    const int position = SendMessageA(voice,TBM_GETPOS,0,0);
    using ra2::events::push_key;
    switch (action) {
    case voice_home:
        // The earlier click on 1334 moved it to maximum. At minimum the grip
        // starts at the left edge, regardless of the optional number label.
        original = position;
        SetFocus(voice);
        if (!push_key(SDL_SCANCODE_HOME)) fail("cannot lower voice volume");
        break;
    case voice_hold: {
        minimum = position;
        RECT bounds{};
        if (minimum >= original || !GetClientRect(voice,&bounds)) fail("cannot locate voice grip");
        POINT pt{7,bounds.bottom-8};
        SDL_Event down{};
        down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        down.button.windowID = sdl_window_id();
        down.button.button = SDL_BUTTON_LEFT;
        down.button.clicks = 1;
        down.button.down = true;
        if (!ClientToScreen(voice,&pt) || !ScreenToClient(MainWindow,&pt) ||
            !ra2::window::to_window(pt.x,pt.y,&down.button.x,&down.button.y) || !SDL_PushEvent(&down))
            fail("cannot press voice grip");
        // The track also captures clicks outside the grip. Only an active
        // drag suppresses End, which must start working again after focus loss.
        if (!push_key(SDL_SCANCODE_END)) fail("cannot check voice drag");
        break;
    }
    case voice_blur:
        if (GetCapture() != voice || position != minimum) fail("voice grip not held at minimum");
        switch_away_and_back(); // The user releases the mouse in another window.
        break;
    case voice_end:
        if (GetCapture() || GetFocus() != voice || position != minimum) fail("voice slider changed on focus loss");
        if (!push_key(SDL_SCANCODE_END)) fail("cannot restore voice volume");
        break;
    case voice_check:
        if (position != original) fail("voice grip still dragging after focus loss");
        break;
    }
}

void picker_input(HWND dialog, int id, int action, int maps = 2)
{
    const bool map = id == 107;
    HWND list = GetDlgItem(dialog,map ? 1363 : 1860);
    if (map && SendMessageA(list,LB_GETCOUNT,0,0) != maps) fail("missing map choices");
    // WS_Wait_Dialog dispatches real keys without the regular dialog loop.
    // Check the resulting focus on the next timer tick before sending End.
    if (action == tab_to_modes) {
        if (GetFocus() != list || SendMessageA(list,LB_GETCURSEL,0,0) != 0)
            fail("click did not focus the first map");
        if (!ra2::events::push_group(SDL_SCANCODE_TAB,SDL_SCANCODE_LSHIFT,SDL_KMOD_LSHIFT))
            fail("could not press Shift+Tab from the map list");
        return;
    }
    if (action == tab_to_maps) {
        if (GetFocus() != GetDlgItem(dialog,1771)) fail("Shift+Tab did not reach the mode list");
        if (!ra2::events::push_key(SDL_SCANCODE_TAB)) fail("could not press Tab from the mode list");
        return;
    }
    if (action == last_map) {
        if (GetFocus() != list) fail("Tab did not return to the map list");
        if (!ra2::events::push_key(SDL_SCANCODE_END)) fail("could not select the last map");
        return;
    }
    const int row_index = action == select_second || (map && (action == enter_selection || action == disabled_map));
    if (action == no_map) {
        SetFocus(list);
        SendMessageA(list,LB_SETCURSEL,-1,0);
        if (SendMessageA(list,LB_GETCURSEL,0,0) != -1) fail("map selection not cleared");
    } else if (action != select_first && action != select_second &&
               SendMessageA(list,LB_GETCURSEL,0,0) != row_index) {
        fail("picker input did not select the expected row");
    }
    if (action == no_map || action == disabled_map || action == enter_selection) {
        // The two negative cases must leave the picker open. The following
        // timer tick will fail if a disabled or empty choice closed it.
        if (map) EnableWindow(GetDlgItem(dialog,1733),action != disabled_map);
        if (!ra2::events::push_key(SDL_SCANCODE_RETURN)) fail("could not press Enter");
        return;
    }
    RECT row{};
    if (map) SendMessageA(list,LB_SETTOPINDEX,0,0);
    if (SendMessageA(list,LB_GETITEMRECT,row_index,LPARAM(&row)) != 0) fail("missing picker row");
    POINT p{(row.left+row.right)/2,(row.top+row.bottom)/2};
    SDL_Event event{};
    int count = 0;
    auto windows = SDL_GetWindows(&count);
    if (windows && count == 1) event.button.windowID = SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    if (!event.button.windowID || !ClientToScreen(list,&p) || !ScreenToClient(MainWindow,&p) ||
        !ra2::window::to_window(p.x,p.y,&event.button.x,&event.button.y))
        fail("could not locate picker row");
    event.button.button = SDL_BUTTON_LEFT;
    event.button.clicks = action == double_click_first ? 2 : 1;
    for (bool down : {true, false}) {
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.down = down;
        if (!SDL_PushEvent(&event)) fail("could not click picker row");
    }
}

void choose_item(HWND dialog, int id, int value)
{
    HWND combo = GetDlgItem(dialog,id);
    if (!combo || !IsWindowVisible(combo) || !IsWindowEnabled(combo)) fail("unavailable player option");
    SetFocus(combo);
    SendMessageA(combo,WM_KEYDOWN,VK_HOME,0);
    // Picking a color or start rebuilds the other combos. Match their item
    // data rather than assuming the same row number on both sides.
    const int count = SendMessageA(combo,CB_GETCOUNT,0,0);
    for (int i = 0; i < count; ++i) {
        const int row = SendMessageA(combo,CB_GETCURSEL,0,0);
        if (row >= 0 && SendMessageA(combo,CB_GETITEMDATA,row,0) == value) return;
        SendMessageA(combo,WM_KEYDOWN,VK_DOWN,0);
    }
    std::fprintf(stderr,"skirmish combo %d missing value %d\n",id,value);
    fail("cannot set player option");
}

void choose_seats(HWND dialog)
{
    choose_opponent(dialog);
    choose_item(dialog,0x6a1,0); choose_item(dialog,0x510,1); // countries
    choose_item(dialog,0x6a2,0); choose_item(dialog,0x522,1); // colors
    choose_item(dialog,0x6a3,1); choose_item(dialog,0x6a4,0); // reversed starts
    choose_item(dialog,0x76d,0); choose_item(dialog,0x76e,1); // opposing teams
}

// Exercise keyboard navigation through a real eight-seat dialog. Wait for
// the event loop to process each key before observing the next focus.
bool navigate_setup(HWND dialog)
{
    using namespace ra2::events;
    static unsigned step = 0;
    const auto edit = GetDlgItem(dialog,1696);
    auto focus = [&](int id) {
        if (GetFocus() != GetDlgItem(dialog,id)) {
            std::fprintf(stderr,"skirmish Tab step %u: focus %d, expected %d\n",step,GetDlgCtrlID(GetFocus()),id);
            fail("wrong skirmish keyboard focus");
        }
    };
    auto preedit = [](const char* text) {
        SDL_Event e{};
        e.type = SDL_EVENT_TEXT_EDITING;
        e.edit.windowID = sdl_window_id();
        e.edit.text = text;
        if (!SDL_PushEvent(&e)) fail("cannot send skirmish preedit");
    };
    if (step == 0) {
        focus(1696);
        preedit("qiao");
    } else if (step == 1) {
        if (!ra2::window::composing(edit) || !push_key(SDL_SCANCODE_TAB)) fail("cannot test IME Tab");
    } else if (step == 2) {
        focus(1696);
        if (!ra2::window::composing(edit)) fail("Tab interrupted IME");
        preedit("");
    } else if (step == 3) {
        if (ra2::window::composing(edit)) fail("IME still open");
        if (!push_group(SDL_SCANCODE_TAB,SDL_SCANCODE_LSHIFT,SDL_KMOD_LSHIFT)) fail("cannot press Shift+Tab");
    } else {
        // Rows 3-7 are vacant. Only their difficulty boxes participate.
        constexpr int stops[] = {1472,1696,1697,1698,1699,1901,1291,1296,1314,1700,1902,
                                 1294,1302,1306,1307,1308,1309,1313,1320,1707,1908,
                                 1358,1321,1683,1297,1686,1292,1690,1693,1450,1559,1472,1696};
        const unsigned i = step - 4;
        focus(stops[i]);
        if (stops[i] == 1358 || stops[i] == 1690) {
            static int toggles = 0, value;
            int now = SendDlgItemMessageA(dialog,stops[i],BM_GETCHECK,0,0);
            if (!toggles) value = now;
            if (now != (toggles == 1 ? !value : value)) fail("skirmish checkbox did not toggle");
            if (toggles < 2) {
                ++toggles;
                if (!push_key(SDL_SCANCODE_SPACE)) fail("cannot toggle skirmish checkbox");
                return false;
            }
            toggles = 0;
        }
        if (i + 1 == std::size(stops)) {
            std::puts("ra2: skirmish keyboard, IME, vacant rows, sliders and buttons OK");
            step = 0;
            return true;
        }
        if (!push_key(SDL_SCANCODE_TAB)) fail("cannot press Tab in skirmish");
    }
    ++step;
    return false;
}

// Reopen setup after exporting the map. Read the actual controls before
// changing any of them. A player on row 8 deliberately leaves a gap.
bool reducing_map()
{
    const char* test = std::getenv("RA2_TEST_RANDOM_PICKER");
    return test && !std::strcmp(test, "shrink");
}

void verify_draft(HWND dialog, int capacity)
{
    check_name_edit(dialog, match_name);
    auto check = [&](int id, int expected) {
        HWND h = GetDlgItem(dialog, id);
        int row = SendMessageA(h, CB_GETCURSEL, 0, 0);
        int value = SendMessageA(h, CB_GETITEMDATA, row, 0);
        if (!h || row < 0 || value != expected) {
            std::fprintf(stderr, "draft control %d value %d, expected %d\n", id, value, expected);
            fail("map change lost a player option");
        }
    };
    const bool sparse = reducing_map();
    check(0x6a1, sparse ? 1 : 0);
    check(0x6a2, sparse ? 5 : 0);
    check(0x6a3, sparse ? (capacity == 8 ? 7 : -2) : 1);
    check(0x76d, 0);
    check(1291, 0);
    check(0x510, 1);
    check(0x522, 1);
    check(0x6a4, 0);
    check(0x76e, 1);
    if (capacity > 2) check(1294, -1);
    if (sparse && capacity == 8) check(0x51d, 1);
    if (sparse && capacity == 4 && IsWindowVisible(GetDlgItem(dialog, 0x51d)))
        fail("computer in a removed row");
    if (SendDlgItemMessageA(dialog, 0x511, TBM_GETPOS, 0, 0) != 7300 ||
        SendDlgItemMessageA(dialog, 1690, BM_GETCHECK, 0, 0) != BST_CHECKED)
        fail("map change lost credits or shield setting");
    std::printf("ra2: restored draft for %d slots, name, teams, start positions and settings OK\n", capacity);
}

void CALLBACK continue_setup(HWND, UINT, UINT_PTR, DWORD)
{
    if (SDL_GetTicks() > deadline) fail("reopened map setup timed out");
    int limit = RuleINI->Get_Int("Trial","SlotLimit",0);
    const bool again = reducing_map() && limit == 8 && !std::getenv("RA2_TRIAL_MAP_FAILED");
    if (next >= (again ? 4 : 1)) return;
    int id = !next ? 258 : next == 1 ? 107 : 261;
    if (WS_Top_Window_ID() != id) return;
    HWND window = WS_Find_Dialog(id);
    if (!window || !IsWindowVisible(window) || !IsWindowEnabled(window) ||
        (id != 107 && !GetWindowLongA(window, DWL_USER))) return;
    switch (next++) {
    case 0: {
        verify_draft(window, limit);
        const int button = again ? 1450 : 1559;
        click(GetDlgItem(window, button), button, window);
        break;
    }
    case 1:
        click(GetDlgItem(window, 1411), 1411, window);
        break;
    case 2:
        SendDlgItemMessageA(window, 1003, TBM_SETPOS, TRUE, 4);
        SendDlgItemMessageA(window, 1030, CB_SETCURSEL, 1, 0);
        SendDlgItemMessageA(window, 1032, CB_SETCURSEL, 60, 0);
        SetDlgItemTextA(window, 1019, "124");
        click(GetDlgItem(window, 1733), 1733, window);
        break;
    case 3: {
        auto* stale = std::fopen("SkirmishMap.txt", "rb");
        if (stale) fail("missing warning before removing a computer");
        std::puts("ra2: warned before removing the last computer");
        click(GetDlgItem(window, 1733), 1733, window);
        break;
    }
    }
}

constexpr int random_windows[] = {258, 107, 261, 261, 107, 261, 261, 261};

void CALLBACK configure_random_setup(HWND, UINT, UINT_PTR, DWORD)
{
    if (SDL_GetTicks() > deadline) fail("random map setup timed out");
    if (next >= std::size(random_windows)) return;
    const int id = random_windows[next];
    if (WS_Top_Window_ID() != id) return;
    HWND dialog = WS_Find_Dialog(id);
    if (!dialog || !IsWindowVisible(dialog) || !IsWindowEnabled(dialog) ||
        (id != 107 && !GetWindowLongA(dialog, DWL_USER))) return;
    static int row;
    auto key = [](SDL_Scancode code) {
        if (!ra2::events::push_key(code)) fail("cannot send map setup key");
    };
    auto item = [&](int control) {
        HWND h = GetDlgItem(dialog, control);
        if (!h || !IsWindowEnabled(h) || !IsWindowVisible(h)) fail("unavailable map control");
        return h;
    };
    // Display_Dialog may pump a timer before the picker sets its initial
    // focus. Wait for setup to finish before sending an edit or a Tab.
    if (id == 261 && (next == 2 || next == 5) && GetFocus() != item(1029)) return;
    // Return goes through the SDL queue. The invalid seed must actually
    // be selected by the picker, not just retain focus from the test.
    if (next == 3 && SendMessageA(item(1019), EM_GETSEL, 0, 0) != MAKELONG(0, 5)) return;
    switch (next++) {
    case 0:
        if (!row) {
            --next;
            row = 1;
            type_player_name(dialog, match_name);
            break;
        }
        check_name_edit(dialog, match_name);
        choose_seats(dialog);
        if (reducing_map()) {
            choose_item(dialog, 0x51d, 1);
            choose_item(dialog, 0x6a3, 7);
            choose_item(dialog, 0x6a1, 1);
            choose_item(dialog, 0x6a2, 5);
        }
        click(item(1450), 1450, dialog);
        break;
    case 1:
        row = SendMessageA(item(1363), LB_GETCURSEL, 0, 0);
        if (row < 0) fail("missing original selection");
        SetFocus(item(1411));
        if (GetFocus() != item(1411)) fail("cannot focus random map button");
        key(SDL_SCANCODE_RETURN);
        break;
    case 2:
        SetFocus(item(1019));
        SetWindowTextA(item(1019), "65536");
        SendMessageA(item(1019), EM_SETSEL, 5, 5);
        key(SDL_SCANCODE_RETURN);
        break;
    case 3:
        if (GetFocus() != item(1019)) fail("invalid seed not rejected");
        key(SDL_SCANCODE_ESCAPE);
        break;
    case 4:
        if (GetFocus() != item(1411) || row != SendMessageA(item(1363), LB_GETCURSEL, 0, 0))
            fail("cancel lost the map or keyboard focus");
        if (auto* stale = std::fopen("SkirmishMap.txt", "rb")) {
            std::fclose(stale);
            fail("cancel created a request");
        }
        click(item(1411), 1411, dialog);
        break;
    case 5:
        if (GetFocus() != item(1029) || SendMessageA(item(1032), CB_GETCURSEL, 0, 0) != 40)
            fail("random map initial focus or ore density");
        key(SDL_SCANCODE_TAB);
        break;
    case 6:
        if (GetFocus() != item(1003)) fail("Tab did not reach player count");
        key(SDL_SCANCODE_END);
        break;
    case 7:
        if (SendMessageA(item(1003), TBM_GETPOS, 0, 0) != 8) fail("cannot change map size in players");
        SendMessageA(item(1029), WM_KEYDOWN, VK_END, 0);
        SetWindowTextA(item(1019), "122");
        SetFocus(item(1019));
        key(SDL_SCANCODE_RETURN);
        break;
    }
}

bool exercise_random_setup()
{
    next = 0;
    deadline = SDL_GetTicks() + 20000;
    const bool resume = ConfigINI.Is_Present("TrialDraft", "Seat0");
    if (!SetTimer(MainWindow, 312, 40, resume ? continue_setup : configure_random_setup))
        fail("no random map test timer");
    const bool started = Skirmish_Mode_Dialog();
    KillTimer(MainWindow, 312);
    if (resume) {
        if ((!started && (!TrialRandomMapRequested || next != 4)) || (started && next != 1))
            fail("unexpected result from restored setup");
        return started;
    }
    if (started || !TrialRandomMapRequested || next != std::size(random_windows) ||
        WS_Find_Dialog(261) || WS_Find_Dialog(107) || WS_Find_Dialog(258))
        fail("map selection did not unwind to the parent");
    auto* file = std::fopen("SkirmishMap.txt", "rb");
    if (!file) fail("no random map request");
    char text[32]{};
    const auto length = std::fread(text, 1, sizeof(text), file);
    std::fclose(file);
    constexpr char expected[] = "8 122 2 0 40\n";
    if (length != sizeof(expected) - 1 || std::memcmp(text, expected, length))
        fail("wrong random map request");
    return false;
}

constexpr Step start_steps[] = {{258,1450}, {107,select_second}, {107,1733},
                                {258,0x6a0}, {258,0x529}, {258,1559}};

void CALLBACK configure_match(HWND, UINT, UINT_PTR, DWORD)
{
    if (SDL_GetTicks() > deadline) fail("skirmish setup timed out");
    if (next == std::size(start_steps)) return;
    const auto [id,button] = start_steps[next];
    if (WS_Top_Window_ID() != id) return;
    HWND dialog = WS_Find_Dialog(id);
    if (!dialog || !IsWindowVisible(dialog) || !IsWindowEnabled(dialog) ||
        (id == 258 && !GetWindowLongA(dialog,DWL_USER))) return;
    const bool one_map = Session.Scenarios.Count() == 1;
    if (button == select_second) {
        picker_input(dialog,id,one_map ? select_first : button, one_map ? 1 : 2);
    } else {
        HWND control = GetDlgItem(dialog,button);
        if (!control || !IsWindowVisible(control) || !IsWindowEnabled(control)) return;
        const bool trial = RuleINI->Get_Bool("Trial","SkirmishDialog",false);
        if (button == 1450 && trial) {
            choose_seats(dialog);
            // A difficulty change and a same-size map change must not
            // silently replace the player's selected starting positions.
            SendDlgItemMessageA(dialog,1291,WM_KEYDOWN,VK_UP,1);
            SendDlgItemMessageA(dialog,1291,WM_KEYDOWN,VK_DOWN,1);
            if (std::getenv("RA2_TEST_SKIRMISH_EXTRA")) {
                // Leave rows 3..7 empty. The last computer takes a random
                // start, and the first computer becomes the human's ally.
                choose_item(dialog,0x51d,1);
                choose_item(dialog,0x6a3,7);
                choose_item(dialog,0x6a1,1);
                choose_item(dialog,0x6a2,5);
                choose_item(dialog,0x76e,0);
            }
            click(control,button,dialog);
        } else if (button == 0x6a0) {
            type_player_name(dialog,match_name);
        } else if (button == 0x529) {
            if (trial && std::getenv("RA2_TEST_SKIRMISH_EXTRA") && !navigate_setup(dialog)) return;
            check_name_edit(dialog,match_name);
            if (Session.Options.ScenarioIndex != (one_map ? 0 : 1)) fail("wrong skirmish map selected");
            if (trial) {
                auto* surface = MultiplayerMapPreview ? MultiplayerMapPreview->Get_Preview_Surface() : nullptr;
                if (!surface || !surface->Get_Pixel(Point2D(0,0))) fail("missing skirmish preview image");
                auto* shield = GetDlgItem(dialog,1690);
                if (!shield || !IsWindowVisible(shield) || !IsWindowEnabled(shield)) fail("shield control disabled");
                const bool requested = std::getenv("RA2_TRIAL_SETUP_SHIELDS") != nullptr;
                if (requested != (SendMessage(shield,BM_GETCHECK,0,0) == BST_CHECKED)) fail("shield default");
            } else choose_seats(dialog);
            SetFocus(control);
            if (!ra2::events::push_key(SDL_SCANCODE_HOME)) fail("cannot adjust game speed");
        } else if (trial && button == 1559 && std::getenv("RA2_TEST_SKIRMISH_TOGGLE")) {
            static bool clicked = false;
            if (!clicked) {
                clicked = true;
                click(GetDlgItem(dialog,1690),1690,dialog);
                return;
            }
            const bool checked = SendDlgItemMessageA(dialog,1690,BM_GETCHECK,0,0) == BST_CHECKED;
            if (checked == (std::getenv("RA2_TRIAL_SETUP_SHIELDS") != nullptr)) fail("shield click ignored");
            click(control,button,dialog);
        } else if (trial && button == 1559 && std::getenv("RA2_TEST_SKIRMISH_EXTRA")) {
            SetFocus(control);
            if (!ra2::events::push_key(SDL_SCANCODE_RETURN)) fail("cannot start skirmish by keyboard");
        } else click(control,button,dialog);
    }
    ++next;
}

constexpr int match_credits = 7300;

void exercise_house_assignment()
{
    if (!Scen || !Rule || !RuleINI || Houses.Count() || PlayerPtr || Scen->TeamsPresent)
        fail("unexpected initial skirmish state");
    // Init_Rules already built the color schemes. The dialog read the countries
    // and sides. As in Read_Scenario_INI, load TeamDelays before Assign_Handicap.
    const int red = Fetch_Scheme_Index_By_Name("Red",53);
    const int blue = Fetch_Scheme_Index_By_Name("Blue",53);
    const int grey = Fetch_Scheme_Index_By_Name("LightGrey",53);
    if (red != Session.Color_Index_To_Scheme(0) || blue != Session.Color_Index_To_Scheme(1) || grey < 0)
        fail("wrong skirmish palette");
    for (int scheme : {red,blue,grey})
        if (!ColorSchemes[scheme]->Converter) fail("missing skirmish color converter");
    ++ScenarioInit;
    if (!Rule->General(*RuleINI) || Rule->TeamDelays.Count() < DIFF_COUNT)
        fail("missing skirmish team delays");
    Assign_Houses();
    --ScenarioInit;

    if (Houses.Count() != 4 || !Scen->TeamsPresent) fail("wrong skirmish house count or teams");
    const char* names[] = {"TeamA","TeamB","Neutral","Special"};
    const int schemes[] = {red,blue,grey,grey};
    for (int i = 0; i < 4; ++i) {
        auto* h = Houses[i];
        if (!h || h->HeapID != i || !h->Class || h->Class != HouseTypes[i] || strcasecmp(h->Class->Name(),names[i]) ||
            h->Scheme != schemes[i] || h->IsHuman != (i == 0) || h->IsPlayerControl != (i == 0))
            fail("wrong house country, color or ownership");
        // The two passive houses have no start or team assigned.
        if (h->Class->IsMultiplayPassive != (i >= 2) || (i >= 2 && h->Difficulty != Scen->CDifficulty))
            fail("wrong passive house");
        const int credits = i < 2 ? match_credits : 0;
        if (h->Available_Money() != credits || (i < 2 && h->Control.InitialCredits != credits))
            fail("wrong house funds");
    }
    if (PlayerPtr != Houses[0] || Session.Players[0]->Player.ID != PlayerPtr->HeapID ||
        PlayerPtr->Difficulty != DIFF_NORMAL || PlayerPtr->StartingPoint != 1 || PlayerPtr->StartingAllies != 0)
        fail("wrong local house");
    if (wcscmp(PlayerPtr->UIName,match_name.wide)) fail("wrong skirmish house name");
    // GUI:AIHard uses slot value 0. Assign_Houses passes that value through.
    const auto* computer = Houses[1];
    if (computer->Difficulty != Session.Options.AISlots.Difficulties[1] || computer->IQ != Rule->MaxIQ ||
        computer->StartingPoint != 0 || computer->StartingAllies != 1)
        fail("wrong computer house");
    std::puts("Assign_Houses: human, hard AI, Neutral and Special, colors, teams, starts and credits OK");
}

void check_session_log()
{
    const int selected = Session.Options.ScenarioIndex;
    auto* map = Session.Scenarios[selected];
    wchar_t previous[DESCRIP_MAX];
    wcscpy(previous, map->Description());
    map->Set_Description(L"河谷𠀀");
    for (int index : {-1,Session.Scenarios.Count(),selected}) {
        Session.Options.ScenarioIndex = index;
        auto* out = std::tmpfile();
        if (!out || !Session.Log_To_File(out) || Session.Options.ScenarioIndex != index)
            fail("logging changed the selected map");
        std::rewind(out);
        char line[256];
        if (!std::fgets(line,sizeof(line),out) ||
            std::strcmp(line, index == selected ? "Scenario = 河谷𠀀\n" : "Scenario = (unavailable)\n") ||
            !std::fgets(line,sizeof(line),out) || std::strcmp(line,"Handle = 桥𠀀北\n"))
            fail("wrong map or player name in session log");
        std::fclose(out);
    }
    map->Set_Description(previous);
}

// Closing the dialog with Start returns to this test. Use the resulting
// session to assign houses without loading a scenario or starting a game.
void exercise_match_setup()
{
    Session.Type = GAME_SKIRMISH;
    ConfigINI.Put_Int("Skirmish","GameMode",1);
    ConfigINI.Put_Int("Skirmish","ScenIndex",0);
    ConfigINI.Put_Int("Skirmish","Credits",match_credits);
    Session.Read_MultiPlayer_Settings();
    for (int i = 0; i < HouseTypes.Count(); ++i) HouseTypes[i]->Read_INI(*RuleINI);
    if (!exercise_setup_dialog() || Session.Players.Count() != 1 || Session.Options.AIPlayers != 1)
        fail("wrong skirmish participants");
    if (Session.MPGameMode != MultiplayerGameMode::Get(1) || Session.Options.MPModeIndex != 1 ||
        Session.Options.ScenarioIndex != 1 || Session.ScenarioMaxPlayers != 2 ||
        strcasecmp(Session.ScenarioFileName,"second.map") || strcasecmp(Scen->ScenarioName,"second.map") ||
        Session.Options.GameSpeed != 6 || Options.GameSpeed != 6) fail("wrong map, mode or speed");
    const auto player = Session.Players[0];
    if (!player || player->Get_Country() != 0 || player->Get_Color() != 0 ||
        player->Get_Start() != 1 || player->Get_Team() != 0) fail("wrong human player settings");
    if (wcscmp(player->Name,match_name.wide)) fail("wrong skirmish player name");
    const auto& ai = Session.Options.AISlots;
    if (ai.Countries[1] != 1 || ai.Colors[1] != 1 || ai.Starts[1] != 0 ||
        ai.Allies[1] != 1 || ai.Difficulties[1] != 0) fail("wrong AI player settings");
    for (int i = 0; i < 8; ++i)
        if (i != 1 && (ai.Countries[i] != -1 || ai.Colors[i] != -1)) fail("unused AI slot filled");

    CCFileClass file("RA2MD.INI");
    CCINIClass saved;
    if (!saved.Load(file,false)) fail("skirmish settings not saved");
    check_saved_name(saved,match_name);
    check_session_log();
    std::puts("Skirmish_Mode_Dialog: Unicode player name, 19-byte limit and reloaded settings OK");
    int type = -1, country = -1, color = -1;
    saved.Get_Int3("Skirmish","Slot01",&type,&country,&color);
    if (Session.Options.Credits != match_credits || saved.Get_Int("Skirmish","Credits",-1) != match_credits ||
        type != 4 || country != 1 || color != 1 || saved.Get_Int("Skirmish","GameMode",-1) != 1 ||
        saved.Get_Int("Skirmish","ScenIndex",-1) != 1 || saved.Get_Int("Skirmish","GameSpeed",-1) != 6)
        fail("wrong saved skirmish settings");
    exercise_house_assignment();
    Clear_Vector(&Session.Players);
    Session.MPGameMode = nullptr;
    Session.Type = GAME_NORMAL;
    std::puts("Skirmish_Mode_Dialog: second map, human, hard AI, teams, starts and saved settings OK");
}

void check_map_warning(HWND dialog)
{
    wchar_t message[128]{};
    SendDlgItemMessageA(dialog,1456,0x4b3,std::size(message),LPARAM(message));
    if (wcscmp(message,L"Could not read the mission files.")) {
        std::fprintf(stderr,"map error: %s\n",Wide_To_Narrow(message));
        fail("missing map error message");
    }
}

bool host_warning_seen;

void CALLBACK close_host_warning(HWND, UINT, UINT_PTR, DWORD)
{
    if (SDL_GetTicks() > deadline) fail("LAN map warning timed out");
    if (host_warning_seen || WS_Top_Window_ID() != 206) return;
    HWND dialog = WS_Find_Dialog(206);
    if (!dialog || !IsWindowVisible(dialog) || !IsWindowEnabled(dialog) ||
        !GetWindowLongA(dialog,DWL_USER)) return;
    HWND ok = GetDlgItem(dialog,1454);
    if (!ok || !IsWindowVisible(ok) || !IsWindowEnabled(ok)) return;
    check_map_warning(dialog);
    host_warning_seen = true;
    click(ok,1454,dialog);
}

// The local map picker runs before a host creates a player or opens a game.
// Exercise only its selection and metadata, using the two generated maps.
void exercise_host_maps()
{
    auto* first = MultiplayerGameMode::Get(0);
    auto* second = MultiplayerGameMode::Get(1);
    if (!first || !second || !Scen || Session.Players.Count()) fail("unexpected LAN map setup");
    const auto lan = Session.LAN;
    const auto options = Session.Options;
    auto* mode = Session.MPGameMode;
    const auto first_filter = first->MapFilter;
    const auto second_filter = second->MapFilter;
    const auto info = std::make_tuple(Session.ScenarioFileLength,Session.ScenarioIsOfficial,Session.ScenarioMaxPlayers);
    auto snapshot = [](const auto& field) {
        std::array<char,sizeof(field)> bytes;
        std::memcpy(bytes.data(),field,bytes.size());
        return bytes;
    };
    const auto filename = snapshot(Session.ScenarioFileName);
    const auto digest = snapshot(Session.ScenarioDigest);
    const auto scenario = snapshot(Scen->ScenarioName);

    second->MPModeIndex = 7;
    first->MapFilter = "standard";
    second->MapFilter = "river";
    auto select = [&](int saved_mode, int saved_index, MultiplayerGameMode* expected, int index) {
        Session.LAN.MPGameMode = saved_mode;
        Session.LAN.ScenIndex = saved_index;
        if (!Prepare_LAN_Host_Map() || Session.MPGameMode != expected ||
            Session.LAN.MPGameMode != expected->MPModeIndex || Session.Options.MPModeIndex != expected->MPModeIndex ||
            Session.LAN.ScenIndex != index || Session.Options.ScenarioIndex != index)
            fail("wrong LAN host mode or map index");
        const auto* map = Session.Scenarios[index];
        const char* name = index ? "second.map" : "mission.map";
        if (!map || strcasecmp(Session.ScenarioFileName,name) || strcasecmp(Scen->ScenarioName,name) ||
            !Session.ScenarioFileLength || Session.ScenarioFileLength != CCFileClass(name).Size() ||
            Session.ScenarioMaxPlayers != 2 || Session.ScenarioIsOfficial != map->Get_Official() ||
            std::strcmp(Session.ScenarioDigest,map->Get_Digest()) ||
            wcscmp(Session.Options.ScenarioDescription,map->Description()))
            fail("wrong LAN host map details");
    };
    host_warning_seen = false;
    deadline = SDL_GetTicks() + 10000;
    if (!SetTimer(MainWindow,313,40,close_host_warning)) fail("cannot schedule LAN map warning check");
    select(0,1,first,1); // Preserve a valid second choice, even when the first map works.
    for (int index : {-1,Session.Scenarios.Count()}) {
        select(7,index,second,1); // Mode 7 only supports the river map.
        if (Set_Scenario_Info_From_Index(index) || Session.ScenarioFileName[0] || Session.ScenarioDigest[0] ||
            Session.ScenarioFileLength || Session.ScenarioIsOfficial || Session.ScenarioMaxPlayers ||
            Session.Options.ScenarioDescription[0]) fail("invalid LAN map left stale details");
    }
    select(7,0,second,1); // The saved index exists but is incompatible.
    select(99,-1,first,0);
    if (host_warning_seen) fail("unexpected LAN map warning");
    first->MapFilter = "unavailable";
    second->MapFilter = "unavailable";
    const bool accepted = Prepare_LAN_Host_Map();
    KillTimer(MainWindow,313);
    if (accepted || !host_warning_seen || WS_Find_Dialog(206) || Session.Players.Count() ||
        Session.MPGameMode != first || Session.LAN.MPGameMode != 0 || Session.LAN.ScenIndex != 0 ||
        Session.Options.MPModeIndex != 0 || Session.Options.ScenarioIndex != 0)
        fail("incompatible LAN maps did not return cleanly");

    first->MapFilter = first_filter;
    second->MapFilter = second_filter;
    second->MPModeIndex = 1;
    Session.LAN = lan;
    Session.Options = options;
    Session.MPGameMode = mode;
    std::tie(Session.ScenarioFileLength,Session.ScenarioIsOfficial,Session.ScenarioMaxPlayers) = info;
    std::memcpy(Session.ScenarioFileName,filename.data(),filename.size());
    std::memcpy(Session.ScenarioDigest,digest.data(),digest.size());
    std::memcpy(Scen->ScenarioName,scenario.data(),scenario.size());
    std::puts("Prepare_LAN_Host_Map: modes 0 and 7, saved choices, invalid indices and no matching map OK");
}

void CALLBACK choose(HWND window, UINT, UINT_PTR timer, DWORD)
{
    if (SDL_GetTicks() > deadline) fail("did not reach expected control");
    if (next == std::size(route)) {
        KillTimer(window,timer);
        return;
    }
    const auto [id, button] = route[next];
    static HWND waiting_page;
    static Uint64 sent;
    static unsigned loops;
    if (waiting_page) {
        if (WS_Top_Window() != waiting_page || !IsWindowVisible(waiting_page))
            fail("Enter with no default button closed the menu");
        // Sample the original pump between timer ticks. Leave generous
        // headroom for repaints and delayed timers without timing CPU use.
        if ((id == 256 || id == 257) && unsigned(MessageLoopCount) - loops > 256 + 2 * (SDL_GetTicks() - sent))
            fail("idle menu polled continuously");
        waiting_page = nullptr;
    }
    if ((button == campaign_shift || button == campaign_return) && id != WS_Top_Window_ID())
        fail("unmatched release or drag-out selected a campaign");
    if (id != WS_Top_Window_ID()) return;
    HWND dialog = WS_Find_Dialog(id);
    if (!dialog || !IsWindowVisible(dialog) || !IsWindowEnabled(dialog)) return;
    // The map and disc prompts use WS_Wait_Dialog. Other modal dialogs
    // store their result address after registration and before displaying.
    if (id != 107 && id != 269 && !GetWindowLongA(dialog,DWL_USER)) return;
    if (id == 226 && next && route[next-1].dialog == 213) {
        if (route[next-1].button == undo_options) check_options(false);
        else reload_options();
    }
    if (id == 213 && button == 1486) check_keys('S');
    if (id == 163) {
        check_options(true);
        if (button == undo_key || button == 1670) check_keys('J');
        if (button == undo_reset) check_keys('K');
    }
    if (id == 206) check_map_warning(dialog);
    if (id == 258) {
        const int previous = route[next-1].button;
        const bool editing = previous == enter_exact_name || previous == enter_long_name;
        const bool sparse = previous == sparse_mode || previous == restore_mode || editing;
        if (previous == sparse_mode || previous == restore_mode || previous == default_modes) {
            const auto name = previous == restore_mode ? exact_name : clipped_name;
            if (std::strncmp(Session.Handle,name.utf8,sizeof(Session.Handle)))
                fail("wrong UTF-8 skirmish handle after loading");
            check_name_edit(dialog,name);
        }
        if (previous == enter_exact_name) check_name_edit(dialog,exact_name);
        if (previous == enter_long_name) check_name_edit(dialog,clipped_name);
        if (editing && GetFocus() != GetDlgItem(dialog,1696)) fail("name lost focus before Escape");
        const int expected = (sparse || previous == enter_selection) ? 1 : 0;
        if ((sparse || previous == default_modes) &&
            (!Session.MPGameMode || Session.MPGameMode->MPModeIndex != (sparse ? 7 : 0) ||
             Session.Options.MPModeIndex != Session.MPGameMode->MPModeIndex ||
             Session.Skirmish.MPGameMode != Session.Options.MPModeIndex))
            fail("wrong initial skirmish mode");
        if (Session.Options.ScenarioIndex != expected || Session.ScenarioMaxPlayers != 2 ||
            strcasecmp(Scen->ScenarioName,expected ? "second.map" : "mission.map") ||
            SendDlgItemMessageA(dialog,1291,CB_GETCOUNT,0,0) != 4)
            fail("invalid skirmish map or AI list");
    }
    if (id == 269) {
        if (route[next-1].dialog == 148) {
            if (Session.Type != GAME_NORMAL || Scen->Campaign != CampaignClass::From_Name("all1"))
                fail("wrong campaign");
        } else if (Session.Type != GAME_SKIRMISH || Session.Players.Count() != 1)
            fail("wrong player count");
        else if (Session.Options.AIPlayers != 1 || Session.Options.AISlots.Difficulties[1] != 0)
            fail("skirmish did not start with one hard opponent");
        else {
            const int side = Session.Players[0]->Get_Country();
            if (side != 0 && side != 1 && side != 9) fail("random choice included a passive country");
        }
    }
    if (button == page_enter || button == play_default) {
        // Restore_Focus targets the dialog, not a specific button.
        SetFocus(dialog);
        if (GetFocus() != dialog || SendMessageA(dialog,DM_GETDEFID,0,0))
            fail("expected the menu itself with no default");
        if (button == play_default) {
            if (!SendMessageA(dialog,DM_SETDEFID,1678,0)) fail("could not set Play Movies as default");
        } else {
            waiting_page = dialog;
            loops = unsigned(MessageLoopCount);
            sent = SDL_GetTicks();
        }
        if (!ra2::events::push_key(SDL_SCANCODE_RETURN)) fail("could not press Enter on menu");
    } else if (button == enter_exact_name || button == enter_long_name)
        type_player_name(dialog,button == enter_exact_name ? exact_name : long_name);
    else if (button == select_first || button == select_second || button == enter_selection ||
        button == double_click_first || button == no_map || button == disabled_map ||
        button == tab_to_modes || button == tab_to_maps || button == last_map)
        picker_input(dialog,id,button);
    else if (button <= open_drop && button >= check_drop) exercise_dropdown(dialog,button);
    else if (button <= keys_open && button >= blur_check) exercise_drop_keys(dialog,button);
    else if (button <= voice_home && button >= voice_check) exercise_voice_drag(dialog,button);
    else if (button <= campaign_press && button >= campaign_check) exercise_campaign(dialog,button);
    else if (button == stop_key) type_shortcut(dialog);
    else if (button == disabled_apply || button == enter_options) {
        // The disabled default must leave the slider focused. After the
        // second Enter, reload_options checks the actual saved preferences.
        auto slider = GetDlgItem(dialog,1334);
        auto apply = GetDlgItem(dialog,1670);
        const auto def = SendMessageA(dialog,DM_GETDEFID,0,0);
        if (!slider || !apply || HIWORD(def) != DC_HASDEFID || LOWORD(def) != 1670)
            fail("wrong default button on the options page");
        if (button == disabled_apply) SetFocus(slider);
        EnableWindow(apply,button == enter_options);
        if (GetFocus() != slider || !ra2::events::push_key(SDL_SCANCODE_RETURN))
            fail("could not press Enter from the voice slider");
    } else if (button == escape || button == undo_key || button == undo_reset || button == undo_options) {
        if (button == undo_options) {
            check_keys('S');
            if (!Init_Hotkeys()) fail("reset removed the local file");
            check_keys('S');
        }
        if (!ra2::events::push_key(SDL_SCANCODE_ESCAPE)) fail("could not press Esc");
    } else {
        const bool setup = button <= no_modes && button >= default_modes;
        HWND control = button == mode_row ? GetCapture() : GetDlgItem(dialog,setup ? 1401 : button);
        if (!control || !IsWindowVisible(control) || !IsWindowEnabled(control)) return;
        if (setup) skirmish_modes(button);
        if (id == 258 && button == 1559) choose_opponent(dialog);
        click(control,button,dialog);
    }
    ++next;
    deadline = SDL_GetTicks() + 20000;
}

bool long_seed_name()
{
    constexpr char file[] = "河湾西岸第十二号随机地图.SED";
    constexpr wchar_t title[] = L"河湾西岸";
    MapSeedClass seed;
    if (CCFileClass(file).Is_Available(0) || !seed.Save_File(file, title)) return false;
    WIN32_FIND_DATAA found{};
    auto search = FindFirstFileA(file, &found);
    if (search == INVALID_HANDLE_VALUE) return false;
    FindClose(search);
    FileEntryClass entry;
    return seed.Read_File(&entry, &found) && entry.Valid && !wcscmp(entry.Descr, title) &&
           !strcasecmp(entry.Filename, file) && seed.Load_File(entry.Filename) &&
           seed.Delete_File(entry.Filename) && !CCFileClass(file).Is_Available(0);
}

// These conversion buffers are used by list and combo controls. Fill all
// eight slots to exercise the last terminator at the end of each array.
bool long_labels()
{
    char label[1031]{};
    wchar_t wide[1031]{};
    std::fill_n(label,1030,'x');
    std::fill_n(wide,1030,L'x');
    for (int i = 0; i < 8; ++i) {
        const auto* a = Narrow_To_Wide(label);
        const auto* b = Wide_To_Narrow(wide);
        if (a[1023] || b[1023] || !std::equal(wide,wide+1023,a) || !std::equal(label,label+1023,b))
            return false;
    }
    return true;
}

bool cancel_rules;
int choice_step;

void CALLBACK pick_rules(HWND window, UINT, UINT_PTR timer, DWORD)
{
    auto dlg = GetActiveWindow();
    auto list = GetDlgItem(dlg,1187);
    if (SDL_GetTicks() > deadline || !list || GetFocus() != list ||
        !GetDlgItem(dlg,1188) || SendMessageA(list,LB_GETCOUNT,0,0) != 2)
        fail("rules picker did not focus both available sets");
    if (choice_step == 0) {
        char label[128]{};
        if (SendMessageA(list,LB_GETCURSEL,0,0) != 0 ||
            SendMessageA(list,LB_GETTEXTLEN,1,0) >= LRESULT(sizeof(label)) ||
            SendMessageA(list,LB_GETTEXT,1,LPARAM(label)) <= 0 ||
            !std::strstr(label,"Orchard") || !std::strstr(label,"RuLeMdExtra.InI") ||
            !ra2::events::push_key(SDL_SCANCODE_DOWN)) fail("wrong rule label or selection");
    } else if (choice_step == 1) {
        if (SendMessageA(list,LB_GETCURSEL,0,0) != 1 ||
            !ra2::events::push_key(cancel_rules ? SDL_SCANCODE_ESCAPE : SDL_SCANCODE_RETURN))
            fail("could not select local RULEMD file");
        KillTimer(window,timer);
    }
    ++choice_step;
}
} // namespace

int test_rules_picker(bool cancel)
{
    cancel_rules = cancel;
    return ra2::game::run_trial_engine(false, [] {
        deadline = SDL_GetTicks() + 8000;
        if (!SetTimer(MainWindow,314,40,pick_rules)) fail("rules picker timer");
    }, [] {
        if (choice_step != 2 || Session.Options.Credits != (cancel_rules ? 8100 : 9400))
            fail("rules picker loaded the wrong set");
        std::printf("Rules_Choice_Dialog: %d credits\n",Session.Options.Credits);
        return 0;
    });
}

bool exercise_setup_dialog()
{
    if (std::getenv("RA2_TEST_RANDOM_PICKER")) return exercise_random_setup();
    next = 0;
    deadline = SDL_GetTicks() + 20000;
    if (!SetTimer(MainWindow,312,40,configure_match)) return false;
    const bool accepted = Skirmish_Mode_Dialog();
    KillTimer(MainWindow,312);
    return accepted && next == std::size(start_steps) && !WS_Find_Dialog(258) && !WS_Find_Dialog(107);
}

int exercise_engine_menu()
{
    // A map line ending exactly at a corner used to alternate between two
    // outside edges forever on some Clang builds. Keep the one visible pixel.
    Point2D start(-3, 7), end(0, 0);
    if (!Clip_Line_To_Rect(start, end, Rect(0, 0, 4, 4)) ||
        start.X || start.Y || end.X || end.Y) fail("corner line clipping");
    if (!long_labels()) fail("long label conversion");
    if (!long_seed_name()) fail("long UTF-8 seed filename");
    const auto campaign = CampaignClass::From_Name("all1");
    if (Session.Scenarios.Count() != 2 || campaign == CAMPAIGN_NONE ||
        strcasecmp(Campaigns[campaign]->ScenarioName,"SCOUT.map"))
        fail("generated map or campaign missing");
    CCFileClass file(Campaigns[campaign]->ScenarioName);
    CCINIClass scout;
    char player[32]{};
    if (!scout.Load(file,false) || scout.Get_Bool("Basic","MultiplayerOnly",true) ||
        !scout.Get_String("Basic","Player","",player,sizeof(player)) || std::strcmp(player,"Home") ||
        scout.Entry_Count("Houses") != 4 || scout.Entry_Count("Units") != 2)
        fail("campaign does not use the single-player map");
    // The bootstrap test releases the modes after testing repeated loads.
    Init_Game_Modes();
    check_player_name_conversions();
    exercise_host_maps();
    next = 0;
    deadline = SDL_GetTicks() + 20000;
    if (!SetTimer(MainWindow,311,40,choose)) return 1;
    // Test the same picker as Select_Game, stopping at the selected entry.
    // Neither operation needs a movie file or starts playback.
    for (int i = 0; i < 2; ++i) {
        int result = Dialog_Box(297,DLGPROC(Movie_List_Dialog_Proc),true);
        if (reinterpret_cast<MovieUnlockableInfo*>(result) != MovieUnlockableInfo::Common ||
            next != std::size_t(2 * (i + 1))) fail("wrong movie selection");
    }
    const bool started = Select_Game(false);
    KillTimer(MainWindow,311);
    const bool ok = !started && next == std::size(route) && !Session.Suspended &&
                    !Session.Players.Count() && !WS_Find_Dialog(269);
    if (HouseTypes.Count() != 10) fail("expected ten country slots");
    Scen->RandomNumber = 12345;
    unsigned mask = 0;
    for (int i = 0; i < 128; ++i) {
        int side = Session.Random_Side();
        if (side != 0 && side != 1 && side != 9) fail("invalid random side");
        mask |= 1u << side;
    }
    if (mask != 0x203) fail("did not select all playable sides");
    if (!ok) fail("did not return cleanly from main menu");
    exercise_match_setup();
    GameActive = false;
    Clear_Scenario();
    if (PlayerPtr || Houses.Count() || Session.Players.Count() || Scen->TeamsPresent)
        fail("skirmish houses not cleared");
    std::puts("Select_Game: movies, options and hotkeys saved and restored, network, campaign, skirmish, map picker and exit OK");
    return 0;
}
