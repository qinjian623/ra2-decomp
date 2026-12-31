// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "../native/shortcuts.h"
#include "../font/localization.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "components.h"
#include "globals.h"
#include "keyboard.h"
#include "msgloop.h"
#include "session.h"
#include "vector.h"
#include "command.h"
#include "loaddlg.h"
#include "ownrdraw.h"
#include "bitfont.h"
#include "netshare.h"
#include "windlg.h"
#include "winstub.h"
#include "resource_ids.h"
#include <commctrl.h>
#include "owner_input_probe.h"

extern bool WindowedMode;
extern KeyboardClass* Keyboard;
namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void Register_Control_Classes();
void Display_Dialog(HWND);
BOOL CALLBACK SetUserData2(HWND, LPARAM);
BOOL CALLBACK ResetControlDrawModeAndTimerProc(HWND, LPARAM);
LRESULT CALLBACK StaticCtrlProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK CtrlProc(HWND, UINT, WPARAM, LPARAM);
void __fastcall SetDialogID(HWND, int);
BOOL CALLBACK ReplaceEditWithListboxProc(HWND, LPARAM);
}
bool __fastcall Has_Dimmed_Background(HWND);
BOOL CALLBACK ODRemoveFromDict(HWND, LPARAM);
void Setup_LAN_Name_Edit(HWND);

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "owner input %d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); \
    std::abort(); } } while (false)

namespace {
using namespace ra2::window;
static_assert(offsetof(OwnerDraw::CellData, string) == offsetof(CellText, text));
static_assert(offsetof(OwnerDraw::CellData, hint) == offsetof(CellText, hint));
static_assert(sizeof(WideWstring) == sizeof(const WCHAR*));
static_assert(OwnerDraw::CellData::TEXT == 1);

using probe::pixels;
using probe::wide_title;

void press(SDL_Scancode code, bool ctrl = false)
{
    probe::press(code, ctrl);
    Windows_Message_Handler();
}

void commit(const char* utf8)
{
    probe::commit(utf8);
    Windows_Message_Handler();
}

std::string title(HWND item)
{
    char text[1024]{};
    GetWindowTextA(item, text, sizeof(text));
    return text;
}

struct SaveWindow : LoadOptionsClass {
    HWND window;
    SaveWindow()
    {
        Style = SAVE;
        State = STATE_PENDING;
        window = OwnerDraw::Begin_Dialog(IDD_MISSION_SAVE, Save_Dialog_Proc, 0);
        CHECK(window);
        SetWindowLongA(window, DWL_USER, LONG(this));
    }
    ~SaveWindow() { OwnerDraw::End_Dialog(window); }
};

int score_ticks;

void CALLBACK slow_score_tick(HWND window, UINT, UINT_PTR id, DWORD)
{
    // A slow redraw leaves the next timer due before this one returns.
    // Bound the sequence so a broken message pump fails instead of hanging.
    if (++score_ticks == 4) CHECK(KillTimer(window, id));
    else SDL_Delay(15);
}

void score_messages()
{
    const auto previous = Session.Type;
    Session.Type = GAME_SKIRMISH;
    HWND dialog = OwnerDraw::Begin_Dialog(0x108, nullptr, 0);
    CHECK(dialog && WS_Top_Window_ID() == 0x108);
    // Use the last player's name field without loading the dialog skin.
    HWND cell = GetDlgItem(dialog, 0x418);
    CHECK(cell && OwnerDraw::SetUserData2(dialog, 0) && OwnerDraw::SetUserData2(cell, 0));
    OwnerDraw::SetDialogID(dialog, 0x108);
    CHECK(OwnerDraw::ResetControlDrawModeAndTimerProc(cell, 0));
    auto previous_proc = SetWindowLongPtrA(cell, GWLP_WNDPROC, LONG_PTR(OwnerDraw::StaticCtrlProc));
    CHECK(previous_proc);
    auto revealing = [cell] {
        const auto& timers = desktop().timers;
        return std::any_of(timers.begin(), timers.end(),
                           [cell](const Timer& timer) { return timer.handle == cell && timer.id == 0; });
    };
    SendMessageA(cell, WM_USER + 238, 0, 0);
    CHECK(!revealing());
    // Late text must still start the reveal. Clearing it stops the timer.
    OwnerDraw::CtrlProc(cell, WM_USER + 178, 0, LPARAM(L"123"));
    CHECK(revealing());
    OwnerDraw::CtrlProc(cell, WM_USER + 178, 0, LPARAM(L""));
    CHECK(!revealing());
    SetWindowLongPtrA(cell, GWLP_WNDPROC, previous_proc);
    CHECK(ODRemoveFromDict(cell, 0) && ODRemoveFromDict(dialog, 0));

    score_ticks = 0;
    CHECK(SetTimer(dialog, 42, 10, slow_score_tick));
    SDL_Delay(15);
    // Clear pumps twice, before the score dialog can check Continue.
    Keyboard->Clear();
    CHECK(score_ticks == 2);
    Windows_Message_Handler();
    CHECK(score_ticks == 3);
    Windows_Message_Handler();
    CHECK(score_ticks == 4);
    Remove_Modeless_Dialog(dialog);
    OwnerDraw::End_Dialog(dialog);
    Session.Type = previous;
}

// A subclass can report a missing item height during initialization.
// Simulate that result without corrupting the underlying SDL list.
struct LobbyRows {
    WNDPROC previous{};
    int height = 0, tint = -1, row = -1;
    bool disabled = false, reject = false;
};

LRESULT CALLBACK lobby_rows(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    auto& rows = *reinterpret_cast<LobbyRows*>(GetWindowLongPtrA(h, GWLP_USERDATA));
    if (msg == LB_GETITEMHEIGHT) return rows.height;
    if (msg == OD_DISABLEPAINT) {
        bool old = rows.disabled;
        rows.disabled = l != 0;
        return old;
    }
    if (msg == WM_USER + 205) {
        CHECK(rows.disabled);
        if (rows.reject) return LB_ERRSPACE;
        return CallWindowProcA(rows.previous, h, LB_ADDSTRING, 0, LPARAM(utf8(l).c_str()));
    }
    if (msg == OD_SETCOLOR) {
        rows.tint = l;
        rows.row = w;
        return 0;
    }
    return CallWindowProcA(rows.previous, h, msg, w, l);
}

void lobby_name(HWND dialog)
{
    // Apply just the original name-field setup. No game-list procedure is
    // installed, so editing the name cannot start a search or send a join.
    Setup_LAN_Name_Edit(dialog);
    OwnerDraw::Display_Dialog(dialog);
    HWND edit = GetDlgItem(dialog, IDC_YOURNAME);
    CHECK(edit && IsWindowEnabled(edit) && IsWindowVisible(edit));
    SetFocus(edit);
    CHECK(GetFocus() == edit && SDL_TextInputActive(desktop().sdl));
    auto expect = [&](const char* value, int units) {
        // Check both the game-facing buffer and the Linux edit. A short read
        // into an exactly sized buffer must not hide a longer internal value.
        WCHAR wide[17]{};
        CHECK(SendDlgItemMessageA(dialog, IDC_YOURNAME, WM_USER + 179, 17, LPARAM(wide)) == units);
        CHECK(!wide[units] && utf8(LPARAM(wide)) == value);
        CHECK(wide_title(edit) == value && title(edit) == value);
        CHECK(GetWindowTextLengthA(edit) == int(std::strlen(value)));
    };
    for (bool paste : {false, true}) {
        // Never touch the desktop clipboard.
        if (paste && std::strcmp(driver(), "dummy")) continue;
        auto type = [&](const char* text) {
            if (!paste) return commit(text);
            CHECK(SDL_SetClipboardText(text));
            press(SDL_SCANCODE_V, true);
        };
        auto replace = [&](const char* text) {
            press(SDL_SCANCODE_A, true);
            type(text);
        };

        replace("桥𠀀北");
        expect("桥𠀀北", 4);
        press(SDL_SCANCODE_LEFT);
        press(SDL_SCANCODE_BACKSPACE);
        expect("桥北", 2);
        type(",");
        expect("桥北", 2);
        type("𠀀");
        expect("桥𠀀北", 4);

        constexpr char full[] = "雪山渡口桥𠀀";
        static_assert(sizeof(full) == 20);
        replace(full);
        type("X");
        expect(full, 7);
        press(SDL_SCANCODE_BACKSPACE);
        expect("雪山渡口桥", 5);

        // Only one byte remains. Reject the complete supplementary character
        // and stop this commit there. The next commit can still use the byte.
        replace("东南西北渡口");
        type("𠀀X");
        expect("东南西北渡口", 6);
        type("X");
        expect("东南西北渡口X", 7);

        // These cases fit in 19 bytes but may exceed the 16 UTF-16 units.
        replace("abcdefghijklmn𠀀");
        type("X");
        expect("abcdefghijklmn𠀀", 16);
        replace("abcdefghijklmno");
        type("𠀀");
        expect("abcdefghijklmno", 15);
        type("p");
        expect("abcdefghijklmnop", 16);
    }
}

void lobby_messages()
{
    // Load only the original lobby controls, with no network procedure.
    HWND dialog = OwnerDraw::Begin_Dialog(IDD_MPLAYER_GAME_LIST, nullptr, 0);
    CHECK(dialog && WS_Top_Window() == dialog);
    HWND list = GetDlgItem(dialog, IDC_PMESSAGES);
    CHECK(list && find(list)->native() && MoveWindow(list, 1, 1, 12, 32, FALSE));
    CHECK(SendMessageA(list, LB_SETITEMHEIGHT, 0, 16) == 0);
    // A six-pixel glyph and one pixel of spacing for every input character.
    BitFont font(nullptr);
    auto* previous = BitFont::Instance;
    auto* data = font.InternalPTR = new BitFont::InternalData{};
    data->FontWidth = 6;
    data->Stride = data->Lines = data->FontHeight = 1;
    data->Count = data->ValidSymbolCount = 1;
    data->SymbolDataSize = 2;
    data->SymbolTable = new unsigned short[65536]();
    data->SymbolTable['?'] = 1;
    data->Bitmaps = new char[2]{6, 0x7e};
    font.Make_Missing_Char();
    BitFont::Instance = &font;

    auto row = [&](int i) {
        WCHAR text[1025]{};
        CHECK(SendMessageA(list, WM_USER + 182, i, LPARAM(text)) >= 0);
        return utf8(LPARAM(text));
    };
    // The control is narrower than its scrollbar. Each row must still
    // consume a complete character, including a supplementary Han glyph.
    _DrawMessage(-1, L"甲𠀀乙", list);
    CHECK(SendMessageA(list, LB_GETCOUNT, 0, 0) == 3);
    CHECK(row(0) == "甲" && row(1) == "𠀀" && row(2) == "乙");
    CHECK(SendMessageA(list, LB_GETTOPINDEX, 0, 0) == 1);
    SendMessageA(list, LB_SETTOPINDEX, 0, 0);
    _DrawMessage(-1, L"丙", list);
    CHECK(row(3) == "丙" && !SendMessageA(list, LB_GETTOPINDEX, 0, 0));

    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    CHECK(MoveWindow(list, 1, 1, 140, 32, FALSE));
    PMessagePrintf(-1, L"%s: %d%%\r\n\r\n乙\r丙\n", L"甲𠀀", 100);
    _DrawMessage(-1, L"", list);
    CHECK(SetWindowLongA(list, GWL_ID, IDC_SMESSAGES) == IDC_PMESSAGES);
    SMessagePrintf(-1, L"[%s] %s", L"蓝", L"部署𠀀");
    CHECK(SetWindowLongA(list, GWL_ID, IDC_PMESSAGES) == IDC_SMESSAGES);
    CHECK(SendMessageA(list, LB_GETCOUNT, 0, 0) == 6);
    CHECK(row(0) == "甲𠀀: 100%" && row(1).empty() && row(2) == "乙" && row(3) == "丙");
    CHECK(row(4).empty() && row(5) == "[蓝] 部署𠀀");

    // Check both the caller's length and the old 1024-unit row capacity.
    // A short overwrite must not append stale units from a previous row.
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    BitFont::Instance = nullptr;
    WCHAR long_line[1026];
    std::fill_n(long_line, 1022, L'A');
    std::memcpy(long_line + 1022, L"𠀀!", sizeof(L"𠀀!"));
    _DrawMessage(-1, long_line, list);
    CHECK(row(0) == std::string(1022, 'A') && row(1) == "𠀀!");
    _SetMessageString(list, long_line, 1023, -1);
    _SetMessageString(list, long_line, 600, -1);
    _SetMessageString(list, L"甲𠀀乙", 2, -1);
    CHECK(row(2) == std::string(1022, 'A') && row(3) == std::string(600, 'A') && row(4) == "甲");
    BitFont::Instance = previous;

    LobbyRows rows;
    const auto old_data = SetWindowLongPtrA(list, GWLP_USERDATA, LONG_PTR(&rows));
    rows.previous = WNDPROC(SetWindowLongA(list, GWL_WNDPROC, LONG(lobby_rows)));
    CHECK(rows.previous);
    _SetMessageString(list, L"红", 1, 17);
    CHECK(!rows.disabled && rows.row == 5 && rows.tint == 17);
    rows.height = LB_ERR;
    _SetMessageString(list, L"绿", 1, -1);
    CHECK(!rows.disabled && rows.row == 5 && SendMessageA(list, LB_GETCOUNT, 0, 0) == 7);
    rows.reject = true;
    _SetMessageString(list, L"蓝", 1, 33);
    CHECK(!rows.disabled && rows.row == 5 && rows.tint == 17);
    CHECK(SetWindowLongA(list, GWL_WNDPROC, LONG(rows.previous)) == LONG(lobby_rows));
    SetWindowLongPtrA(list, GWLP_USERDATA, old_data);
    CHECK(row(5) == "红" && row(6) == "绿");
    lobby_name(dialog);
    OwnerDraw::End_Dialog(dialog);
}

void edit_lifetime()
{
    int caller = 47;
    constexpr int id = 12001;
    HWND edit = CreateWindowExA(0, "Edit", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                1, 1, 100, 20, MainWindow, HMENU(id), ProgramInstance, nullptr);
    CHECK(edit && GetDlgItem(MainWindow, id) == edit);
    SetWindowLongPtrA(edit, GWLP_USERDATA, LONG_PTR(&caller));
    CHECK(OwnerDraw::ReplaceEditWithListboxProc(edit, 0));
    HWND replacement = GetDlgItem(MainWindow, id);
    CHECK(replacement && replacement != edit && Has_Dimmed_Background(replacement));
    CHECK(!IsWindowEnabled(edit) && !IsWindowVisible(edit));
    CHECK(GetWindowLongPtrA(edit, GWLP_USERDATA) == LONG_PTR(&caller));
    CHECK(!GetWindowLongPtrA(replacement, GWLP_USERDATA));
    SetWindowLongPtrA(replacement, GWLP_USERDATA, LONG_PTR(&caller));
    for (int pass = 0; pass < 2; ++pass) {
        CHECK(ODRemoveFromDict(replacement, 0));
        CHECK(!Has_Dimmed_Background(replacement));
        CHECK(ODRemoveFromDict(edit, 0));
        CHECK(GetWindowLongPtrA(edit, GWLP_USERDATA) == LONG_PTR(&caller));
        CHECK(GetWindowLongPtrA(replacement, GWLP_USERDATA) == LONG_PTR(&caller));
    }
    CHECK(DestroyWindow(replacement));
    CHECK(DestroyWindow(edit));
    CHECK(caller == 47);
}

// The engine keeps a second copy of these rows in ArrayList. Exercise
// its constructors and assignment independently of the SDL controls.
void stored_columns()
{
    using namespace OwnerDraw;
    static_assert(sizeof(ArrayList<CellData>) == 2*sizeof(int) + sizeof(CellData*));
    CellData cell;
    cell.type = CellData::TEXT;
    cell.string.set(L"15:17");
    cell.hint.set(L"河谷存档");
    ColumnData dates;
    CHECK(dates.cells.setSize(25,cell));
    CellData* row = nullptr;
    CHECK(dates.cells.getPointer(&row, 24));
    row->hint.set(L"上一份");
    CHECK(dates.cells.addHead(*row));
    CHECK(dates.cells.getPointer(&row, 0) && utf8(LPARAM(row->hint.get())) == "上一份");
    ArrayList<ColumnData> columns;
    for (int i = 0; i < 12; ++i) CHECK(columns.addTail(dates));
    dates.cells.clear();
    ColumnData* last = nullptr;
    CHECK(columns.getPointer(&last, 11));
    CHECK(last->cells.getPointer(&row, 25) && utf8(LPARAM(row->hint.get())) == "上一份");
    CHECK(last->cells.remove(0) && last->cells.setSize(3,cell));
    CHECK(last->cells.getPointer(&row, 2) && utf8(LPARAM(row->hint.get())) == "河谷存档");
    row->string.set(L"16:12");
    CHECK(last->cells.setSize(27,*row));
    CHECK(last->cells.getPointer(&row, 26) && utf8(LPARAM(row->string.get())) == "16:12");
    for (int i = 0; i < 10; ++i) CHECK(columns.remove(0));
    CHECK(columns.getPointer(&last, 0) && last->cells.length() == 26);
    CHECK(last->cells.getPointer(&row, 2) && utf8(LPARAM(row->string.get())) == "15:17");
    CHECK(columns.getPointer(&last, 1) && last->cells.length() == 27);
}

void save_dialog()
{
    SaveWindow save;
    HWND edit = GetDlgItem(save.window, IDC_MISSION_SAVE_DESC);
    HWND list = GetDlgItem(save.window, IDC_MISSION_SAVE_LIST);
    CHECK(edit && list && find(edit)->native());
    FileEntryClass entry;
    std::memcpy(entry.Descr, L"峡谷伏击", sizeof(L"峡谷伏击"));
    CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(&entry)) == 0);
    CHECK(SendMessageA(list, LB_SETITEMDATA, 0, LPARAM(&entry)) == 0);
    CHECK(SendMessageA(edit, 0x4b2, 0, LPARAM(L"First slot")));
    OwnerDraw::Display_Dialog(save.window);
    CHECK(GetFocus() == edit && SDL_TextInputActive(desktop().sdl));
    CHECK(SendMessageA(edit, get_edit_limit, 0, 0) == 79);
    auto before = pixels(list, 220, 1, 166, 14);
    OwnerDraw::CellData cell;
    cell.type = OwnerDraw::CellData::TEXT;
    cell.string.set(L"2026-03-10");
    CHECK(SendMessageA(list, OD_SETCELL, MAKEWPARAM(255, 0), LPARAM(&cell)) == 255);
    cell.string.set(L"15:17");
    CHECK(SendMessageA(list, OD_SETCELL, MAKEWPARAM(315, 0), LPARAM(&cell)) == 315);
    CHECK(pixels(list, 220, 1, 166, 14) != before);
    WCHAR desc[128]{};
    CHECK(SendMessageA(list, 0x4b6, 0, LPARAM(desc)) == 4 && utf8(LPARAM(desc)) == "峡谷伏击");
    CHECK(SendMessageA(list, LB_GETITEMDATA, 0, 0) == LPARAM(&entry));
    // Slots with a common prefix must remain distinguishable even when
    // date and time columns leave too little room for the full name.
    WCHAR name[80]{};
    std::fill_n(name, 78, L'雪');
    for (int i = 1; i <= 2; ++i) {
        name[78] = i == 1 ? L'A' : L'B';
        CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(name)) == i);
        CHECK(SendMessageA(list, 0x4b6, i, LPARAM(desc)) == 79 && !std::memcmp(desc, name, sizeof(name)));
        CHECK(SendMessageA(list, OD_SETCELL, MAKEWPARAM(255, i), LPARAM(&cell)) == 255);
    }
    const int row = find(list)->row_height;
    auto sample = [&](int index, int x, int width) { return pixels(list, x, index * row + 1, width, row - 2); };
    CHECK(sample(1, 5, 244) != sample(2, 5, 244));
    CHECK(sample(1, 255, 79) == sample(2, 255, 79));
    // Dates, times and cell tips are stored in separate owner-draw columns.
    // Grow both columns beyond their first two allocations, then remove rows
    // from the middle so the last row has to move and survive shrinking.
    WCHAR slot[] = L"河谷存档 A";
    for (int i = 3; i < 25; ++i) {
        slot[5] = L'A' + i;
        CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(slot)) == i);
        cell.hint.set(slot);
        cell.string.set(L"2026-03-11");
        CHECK(SendMessageA(list, OD_SETCELL, MAKEWPARAM(255, i), LPARAM(&cell)) == 255);
        cell.string.set(L"16:12");
        CHECK(SendMessageA(list, OD_SETCELL, MAKEWPARAM(315, i), LPARAM(&cell)) == 315);
    }
    cell.hint.set(L"");
    auto check_tip = [&](int column, int index, const char* expected) {
        WCHAR tip[80]{};
        const int height = SendMessageA(list, LB_GETITEMHEIGHT, 0, 0);
        CHECK(height > 0);
        SendMessageA(list, OD_GETCELLTIP, MAKEWPARAM(column, index * height + 1), LPARAM(tip));
        CHECK(utf8(LPARAM(tip)) == expected);
    };
    check_tip(264, 10, "河谷存档 K");
    check_tip(325, 24, "河谷存档 Y");
    for (int i = 24; i > 3; --i)
        CHECK(SendMessageA(list, LB_DELETESTRING, 3, 0) == i);
    check_tip(264, 3, "河谷存档 Y");
    check_tip(325, 3, "河谷存档 Y");
    CHECK(SendMessageA(list, LB_DELETESTRING, 3, 0) == 3);
    CHECK(SendMessageA(list, LB_DELETESTRING, 2, 0) == 2);
    CHECK(SendMessageA(list, LB_DELETESTRING, 1, 0) == 1);
    SetFocus(list);
    press(SDL_SCANCODE_DOWN);
    CHECK(GetFocus() == edit && wide_title(edit) == "峡谷伏击");
    commit("霜桥突围");
    CHECK(title(edit) == "霜桥突围" && wide_title(edit) == title(edit));
#ifdef RA2_MENU_CHINESE
    CHECK(ra2::i18n::measure_control("霜桥突围") == 56);
    CHECK(pixels(edit, 4, 4, 14, 14) != pixels(edit, 18, 4, 14, 14));
    auto caret = pixels(edit, 60, 0, 1, 20);
    CHECK(std::count(caret.begin(), caret.end(), 0xffcc78u) > 5);
    SendMessageA(edit, WM_LBUTTONDOWN, 0, MAKELPARAM(32, 8));
    SendMessageA(edit, WM_LBUTTONUP, 0, MAKELPARAM(32, 8));
    CHECK(SendMessageA(edit, EM_GETSEL, 0, 0) == MAKELONG(6, 6));
    // These names contain characters outside the fixed menu dictionary.
    // Compare the glyphs as well as the UTF-16 text to catch tofu boxes.
    for (auto* name : {"龚璟轩", "谭曦", "周雨桐", "李涵宇"}) {
        press(SDL_SCANCODE_A, true);
        commit(name);
        CHECK(wide_title(edit) == name && title(edit) == name);
        CHECK(pixels(edit, 4, 4, 14, 14) != pixels(edit, 18, 4, 14, 14));
    }
    // A mixed line uses the same font for its ASCII prefix and Chinese
    // suffix. Hit tests and the caret must use the same advances.
    press(SDL_SCANCODE_A, true);
    commit("iiii霜");
    press(SDL_SCANCODE_LEFT);
    const int end = 4 + ra2::i18n::measure_control("iiii霜") - 14;
    auto cursor = pixels(edit, end, 0, 1, 20);
    CHECK(std::count(cursor.begin(), cursor.end(), 0xffcc78u) > 5);
    SendMessageA(edit, WM_LBUTTONDOWN, 0, MAKELPARAM(end, 8));
    SendMessageA(edit, WM_LBUTTONUP, 0, MAKELPARAM(end, 8));
    CHECK(SendMessageA(edit, EM_GETSEL, 0, 0) == MAKELONG(4, 4));
    press(SDL_SCANCODE_A, true);
    commit("霜桥突围");
#endif
    press(SDL_SCANCODE_LEFT);
    press(SDL_SCANCODE_BACKSPACE);
    CHECK(wide_title(edit) == "霜桥围");
    press(SDL_SCANCODE_HOME);
    press(SDL_SCANCODE_DELETE);
    CHECK(wide_title(edit) == "桥围");
    press(SDL_SCANCODE_A, true);
    commit("中📁文");
    CHECK(wide_title(edit) == "中📁文");
#ifdef RA2_MENU_CHINESE
    // The emoji is not in the control font. Only its own glyph is
    // replaced on screen, while the field still retains the original.
    auto mixed = pixels(edit, 4, 4, 64, 14);
    CHECK(SetWindowTextA(edit, "中?文") && pixels(edit, 4, 4, 64, 14) == mixed);
    CHECK(SetWindowTextA(edit, "中📁文"));
#endif
    press(SDL_SCANCODE_LEFT);
    press(SDL_SCANCODE_BACKSPACE);
    CHECK(wide_title(edit) == "中文");
    char too_short[3]{};
    CHECK(!GetWindowTextA(edit, too_short, sizeof(too_short)) && !*too_short);
    // Never read or change a real desktop clipboard.
    if (std::strcmp(driver(), "dummy") == 0) {
        CHECK(SDL_SetClipboardText("雾港伏击\r\nsecond line"));
        press(SDL_SCANCODE_A, true);
        press(SDL_SCANCODE_V, true);
        CHECK(wide_title(edit) == "雾港伏击");
        press(SDL_SCANCODE_A, true);
        press(SDL_SCANCODE_X, true);
        CHECK(title(edit).empty());
        press(SDL_SCANCODE_V, true);
        CHECK(title(edit) == "雾港伏击");
        SendMessageA(edit, EM_SETREADONLY, TRUE, 0);
        CHECK(SDL_SetClipboardText("拒绝"));
        SendMessageA(edit, WM_PASTE, 0, 0);
        CHECK(title(edit) == "雾港伏击");
        SendMessageA(edit, EM_SETREADONLY, FALSE, 0);
    }
    // The unskinned dialog still receives the engine's length message.
    SendMessageA(edit, EM_SETLIMITTEXT, 79, 0);
    press(SDL_SCANCODE_A, true);
    std::string full;
    for (int i = 0; i < 78; ++i) full += "雪";
    commit((full + "📁").c_str());
    CHECK(wide_title(edit) == full && title(edit) == full);
    commit("狼山");
    CHECK(wide_title(edit) == full + "狼" && title(edit) == wide_title(edit));
    CHECK(find(edit)->offset > 0 && find(edit)->offset % 3 == 0);
    probe::save_replacement(edit);
    press(SDL_SCANCODE_A, true);
    commit("雪岭");
    CHECK(wide_title(edit) == "雪岭" && !find(edit)->offset);
    SDL_Event composing{};
    composing.type = SDL_EVENT_TEXT_EDITING;
    composing.edit.windowID = probe::id();
    composing.edit.text = "xue";
    CHECK(SDL_PushEvent(&composing));
    press(SDL_SCANCODE_TAB);
    CHECK(GetFocus() == edit && find(edit)->preedit == "xue");
    composing.edit.text = "";
    CHECK(SDL_PushEvent(&composing));
    press(SDL_SCANCODE_TAB);
    CHECK(GetFocus() == list && !SDL_TextInputActive(desktop().sdl));
    probe::key(SDL_SCANCODE_LSHIFT, true, SDL_KMOD_SHIFT);
    probe::press(SDL_SCANCODE_TAB);
    probe::key(SDL_SCANCODE_LSHIFT, false);
    Windows_Message_Handler();
    CHECK(GetFocus() == edit && SDL_TextInputActive(desktop().sdl));
    CHECK(wide_title(edit) == "雪岭" && title(edit) == "雪岭");
    press(SDL_SCANCODE_RETURN);
    CHECK(save.State == LoadOptionsClass::STATE_OK);
    save.State = LoadOptionsClass::STATE_PENDING;
    press(SDL_SCANCODE_ESCAPE);
    CHECK(save.State == LoadOptionsClass::STATE_CLOSE);
    save.State = LoadOptionsClass::STATE_PENDING;
    SendMessageA(save.window, WM_CLOSE, 0, 0);
    CHECK(save.State == LoadOptionsClass::STATE_CLOSE);
}

void load_dialog()
{
    struct LoadWindow : LoadOptionsClass {
        using LoadOptionsClass::Resume_Load_Dialog;
        HWND open()
        {
            Style = LOAD;
            State = STATE_PENDING;
            HWND dialog = OwnerDraw::Begin_Dialog(IDD_MISSION_LOAD, Load_Dialog_Proc, 0);
            CHECK(dialog);
            SetWindowLongA(dialog, DWL_USER, LONG(this));
            return dialog;
        }
    } load;
    HWND window = load.open();
    HWND list = GetDlgItem(window, IDC_MISSION_LOAD_LIST);
    CHECK(list);
    FileEntryClass files[2];
    std::memcpy(files[0].Descr, L"溪岸", sizeof(L"溪岸"));
    std::memcpy(files[1].Descr, L"雪岭", sizeof(L"雪岭"));
    for (int i = 0; i < 2; ++i) {
        CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(&files[i])) == i);
        CHECK(SendMessageA(list, LB_SETITEMDATA, i, LPARAM(&files[i])) != LB_ERR);
    }
    OwnerDraw::Display_Dialog(window);
    CHECK(SendMessageA(list, LB_SETCURSEL, 0, 0) == 0);
    SetFocus(list);
    press(SDL_SCANCODE_RETURN);
    CHECK(load.State == LoadOptionsClass::STATE_LOAD);
    // The original dialog is hidden while loading. A failed read should
    // return to that same list with the same selection and keyboard focus.
    ShowWindow(window, SW_HIDE);
    CHECK(!IsWindowVisible(window));
    load.Resume_Load_Dialog(window);
    CHECK(load.State == LoadOptionsClass::STATE_PENDING && IsWindowVisible(window) && GetFocus() == list);
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 0);
    press(SDL_SCANCODE_DOWN);
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 1);
    press(SDL_SCANCODE_ESCAPE);
    CHECK(load.State == LoadOptionsClass::STATE_CLOSE);
    load.State = LoadOptionsClass::STATE_PENDING;
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    press(SDL_SCANCODE_RETURN);
    CHECK(load.State == LoadOptionsClass::STATE_PENDING && IsWindowVisible(window));
    SendMessageA(window, WM_CLOSE, 0, 0);
    CHECK(load.State == LoadOptionsClass::STATE_CLOSE);
    OwnerDraw::End_Dialog(window);
}

// Only the engine's dialog procedure runs here. STATE_OK is its request
// to display the confirmation, never an instruction to remove a file.
void delete_dialog()
{
    struct DeleteWindow : LoadOptionsClass {
        HWND open()
        {
            Style = WWDELETE;
            State = STATE_PENDING;
            HWND dialog = OwnerDraw::Begin_Dialog(IDD_MISSION_DELETE, Delete_Dialog_Proc, 0);
            CHECK(dialog);
            SetWindowLongA(dialog, DWL_USER, LONG(this));
            return dialog;
        }
    } screen;
    HWND window = screen.open();
    HWND list = GetDlgItem(window, IDC_MISSION_DELETE_LIST);
    HWND button = GetDlgItem(window, 1736);
    CHECK(list && button && LOWORD(SendMessageA(window, DM_GETDEFID, 0, 0)) == 1736);
    OwnerDraw::Display_Dialog(window);
    SetFocus(list);
    auto pending = [&] {
        CHECK(IsWindowVisible(window) && !find(window)->ended);
        CHECK(screen.State == LoadOptionsClass::STATE_PENDING);
    };
    press(SDL_SCANCODE_RETURN);
    pending();
    FileEntryClass entry;
    std::memcpy(entry.Descr, L"雪岭", sizeof(L"雪岭"));
    CHECK(SendMessageA(list, 0x4cd, 0, LPARAM(&entry)) == 0);
    CHECK(SendMessageA(list, LB_SETITEMDATA, 0, LPARAM(&entry)) != LB_ERR);
    SendMessageA(list, LB_SETCURSEL, -1, 0);
    press(SDL_SCANCODE_RETURN);
    pending();
    CHECK(SendMessageA(list, LB_SETCURSEL, 0, 0) == 0);
    EnableWindow(button, FALSE);
    press(SDL_SCANCODE_RETURN);
    pending();
    EnableWindow(button, TRUE);
    probe::key(SDL_SCANCODE_RETURN, true);
    Windows_Message_Handler();
    CHECK(screen.State == LoadOptionsClass::STATE_OK && IsWindowVisible(window));
    screen.State = LoadOptionsClass::STATE_PENDING;
    SDL_Event held{};
    held.type = SDL_EVENT_KEY_DOWN;
    held.key.windowID = probe::id();
    held.key.scancode = SDL_SCANCODE_RETURN;
    held.key.down = held.key.repeat = true;
    CHECK(SDL_PushEvent(&held));
    probe::key(SDL_SCANCODE_RETURN, false);
    Windows_Message_Handler();
    pending();
    CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 0);
    CHECK(SendMessageA(list, LB_GETITEMDATA, 0, 0) == LPARAM(&entry));
    press(SDL_SCANCODE_ESCAPE);
    CHECK(screen.State == LoadOptionsClass::STATE_CLOSE);
    screen.State = LoadOptionsClass::STATE_PENDING;
    SendMessageA(window, WM_CLOSE, 0, 0);
    CHECK(screen.State == LoadOptionsClass::STATE_CLOSE);
    OwnerDraw::End_Dialog(window);
}

void shortcuts()
{
    using ra2::game::Shortcuts;
    Shortcuts settings({});
    const auto initial = Shortcuts::capture();
    HWND window = OwnerDraw::Begin_Dialog(IDD_OPT_KEYBOARD, Shortcuts::process, 0);
    CHECK(window);
    int result = -1;
    SetWindowLongA(window, DWL_USER, LONG(&result));
    SetWindowLongPtrA(window, GWLP_USERDATA, LONG_PTR(&settings));
    SendMessageA(window, OD_SUBCLASSED, 0, 0);
    OwnerDraw::Display_Dialog(window);
    auto combo = GetDlgItem(window, IDC_KEY_CATEGORY);
    auto list = GetDlgItem(window, IDC_KEY_COMMANDS);
    auto hotkey = GetDlgItem(window, IDC_KEY_HOTKEY);
    int row = -1;
    for (int i = 0; i < SendMessageA(combo, CB_GETCOUNT, 0, 0); ++i) {
        SendMessageA(combo, CB_SETCURSEL, i, 0);
        SendMessageA(window, WM_COMMAND, MAKEWPARAM(IDC_KEY_CATEGORY, CBN_SELCHANGE), LPARAM(combo));
        CHECK(!title(combo).empty() && title(combo).find("FATAL") == std::string::npos);
        for (int j = 0; j < SendMessageA(list, LB_GETCOUNT, 0, 0); ++j) {
            auto cmd = reinterpret_cast<CommandClass*>(SendMessageA(list, LB_GETITEMDATA, j, 0));
            WCHAR text[256]{};
            CHECK(cmd && SendMessageA(list, 0x4b6, j, LPARAM(text)) > 0);
            auto value = utf8(LPARAM(text));
            CHECK(value.find("MISSING:") == std::string::npos && value.find("***FATAL") == std::string::npos);
            if (!std::strcmp(cmd->Get_Unique_Name(), "StopObject")) row = j;
        }
        if (row >= 0) break;
    }
    CHECK(row >= 0);
    SendMessageA(list, LB_SETCURSEL, row, 0);
    SendMessageA(window, WM_COMMAND, MAKEWPARAM(IDC_KEY_COMMANDS, LBN_SELCHANGE), LPARAM(list));
    CHECK(GetFocus() == hotkey);
    auto before = pixels(hotkey, 3, 2, 120, 16);
    press(SDL_SCANCODE_J, true);
    CHECK(SendMessageA(hotkey, HKM_GETHOTKEY, 0, 0) == MAKEWORD('J', HOTKEYF_CONTROL));
    CHECK(pixels(hotkey, 3, 2, 120, 16) != before);
    press(SDL_SCANCODE_RETURN);
    CHECK(Shortcuts::capture()['J' | WWKEY_CTRL_BIT] == "StopObject");
    press(SDL_SCANCODE_ESCAPE);
    CHECK(!settings.applied && result == 18 && Shortcuts::capture() == initial);
    OwnerDraw::End_Dialog(window);

    // A mission starts with trial defaults and then loads the user profile.
    // Esc must restore the latter even after reset or a conflicting bind.
    ra2::game::TrialShortcuts trial(true, true);
    auto profile = initial;
    profile.erase('S');
    profile['A'] = "StopObject";
    profile['G'] = "GuardObject";
    Shortcuts::restore(profile);
    window = OwnerDraw::Begin_Dialog(IDD_OPT_KEYBOARD, Shortcuts::process, 0);
    CHECK(window);
    result = -1;
    SetWindowLongA(window, DWL_USER, LONG(&result));
    SendMessageA(window, OD_SUBCLASSED, 0, 0);
    OwnerDraw::Display_Dialog(window);
    list = GetDlgItem(window, IDC_KEY_COMMANDS);
    SendMessageA(list, LB_SETCURSEL, row, 0);
    SendMessageA(window, WM_COMMAND, MAKEWPARAM(IDC_KEY_COMMANDS, LBN_SELCHANGE), LPARAM(list));
    CHECK(GetFocus() == GetDlgItem(window, IDC_KEY_HOTKEY));
    HWND warning = GetDlgItem(window, 1597);
    CHECK(title(warning) == "Base command key");
    CHECK(Shortcuts::key_name(profile, "StopObject") == "-");
    {
        ra2::game::TrialShortcuts factory(true, false);
        CHECK(Shortcuts::key_name(profile, "StopObject") == "A");
        CHECK(!factory.conflict(VK_HOME) && factory.conflict('P'));
        ra2::game::TrialShortcuts solo(false, false);
        CHECK(solo.conflict(VK_HOME) && !solo.conflict('P'));
    }
    for (auto key : {SDL_SCANCODE_F5, SDL_SCANCODE_F6, SDL_SCANCODE_F9, SDL_SCANCODE_F10,
                     SDL_SCANCODE_F12, SDL_SCANCODE_R, SDL_SCANCODE_P, SDL_SCANCODE_1,
                     SDL_SCANCODE_M, SDL_SCANCODE_HOME, SDL_SCANCODE_END, SDL_SCANCODE_A, SDL_SCANCODE_D}) {
        press(key);
        CHECK(!title(warning).empty());
        press(SDL_SCANCODE_RETURN);
        CHECK(Shortcuts::capture() == profile);
    }
    press(SDL_SCANCODE_G);
    CHECK(title(warning) == "Replaces assigned command");
    CHECK(!title(GetDlgItem(window, IDC_KEY_ASSIGNED_TO)).empty());
    press(SDL_SCANCODE_RETURN);
    CHECK(Shortcuts::capture()['G'] == "StopObject" && title(warning).empty());
    press(SDL_SCANCODE_R, true);
    CHECK(title(warning).empty());
    press(SDL_SCANCODE_RETURN);
    CHECK(Shortcuts::capture()['R' | WWKEY_CTRL_BIT] == "StopObject");
    press(SDL_SCANCODE_BACKSPACE);
    CHECK(title(warning) == "Assign to clear shortcut");
    press(SDL_SCANCODE_RETURN);
    CHECK(Shortcuts::key_name(Shortcuts::capture(), "StopObject") == "-");
    SendDlgItemMessageA(window, IDC_KEY_RESET_ALL, BM_CLICK, 0, 0);
    CHECK(Shortcuts::capture() == initial);
    press(SDL_SCANCODE_ESCAPE);
    CHECK(result == IDCANCEL && Shortcuts::capture() == profile);
    OwnerDraw::End_Dialog(window);
}
} // namespace

int main()
{
    ra2::EngineComponents components;
    CHECK(ra2::window::initialize());
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    WindowedMode = GameInFocus = true;
    Create_Main_Window(ProgramInstance, SW_SHOWNORMAL, 800, 600);
    CHECK(MainWindow);
    const char* caption = "Linux / 溪岸演练";
    CHECK(SetWindowTextA(MainWindow, caption) && title(MainWindow) == caption);
    CHECK(!std::strcmp(SDL_GetWindowTitle(ra2::window::desktop().sdl), caption));
    OwnerDraw::Register_Control_Classes();
    score_messages();
    lobby_messages();
    edit_lifetime();
    stored_columns();
    save_dialog();
    load_dialog();
    delete_dialog();
    shortcuts();
    DestroyWindow(MainWindow);
    Keyboard = nullptr;
    std::printf("%s: skirmish score, save, load, delete and hotkey dialogs, UTF-8 input and UTF-16 text passed\n", ra2::window::driver());
    ra2::window::shutdown();
}
