// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "always.h"
#include "options_dialog.h"
#include "globals.h"
#include "goptions.h"
#include <commctrl.h>

namespace OwnerDraw { int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM); }

namespace ra2::audio {
namespace {
constexpr int list = 1328, start = 1329, shuffle = 1331, repeat = 1332, halt = 1333, prompt = 1685;
constexpr int back = 18;
struct Channel {
    Kind kind;
    int slider, label, button;
    const char* text;
};
constexpr Channel channels[] = {
    {Kind::music, 1327, 3110, OptionsDialog::music, "Music"},
    {Kind::sound, 1330, 3111, OptionsDialog::sound, "Effects"},
    {Kind::voice, 1334, 3112, OptionsDialog::voice, "EVA"}
};

RECT bounds(HWND window, int id)
{
    RECT rect{};
    GetWindowRect(GetDlgItem(window, id), &rect);
    POINT origin{rect.left, rect.top};
    ScreenToClient(window, &origin);
    return {origin.x, origin.y, origin.x + rect.right - rect.left, origin.y + rect.bottom - rect.top};
}

void percent(HWND window, int id, int value)
{
    SetDlgItemTextA(window, id, (std::to_string(value) + "%").c_str());
}

std::string display(const Item& item)
{
    constexpr const char* sides[] = {"Allied", "Russian", "Yuri"};
    if (item.kind == Kind::voice && item.side >= 0 && item.side < 3)
        return std::string(sides[item.side]) + " / " + item.name;
    std::string text = item.title.empty() ? item.name : item.title;
    if (item.seconds > 0) {
        char duration[24];
        std::snprintf(duration, sizeof(duration), "  [%d:%02d]", item.seconds / 60, item.seconds % 60);
        text += duration;
    }
    return text;
}

bool checked(HWND window, int control)
{
    return IsDlgButtonChecked(window, control) == BST_CHECKED;
}
} // namespace

OptionsDialog::~OptionsDialog()
{
    if (window) finish(false);
}

bool OptionsDialog::populate(HWND dialog)
{
    auto* audio = Library::current();
    if (window || !audio || !GetWindowLongA(dialog, DWL_USER)) return false;
    const auto tracks = bounds(dialog, list), first = bounds(dialog, start), last = bounds(dialog, halt);
    const auto options = bounds(dialog, shuffle), apply = bounds(dialog, save);
    const int slot = (options.top - tracks.top) / 3;
    const int gap = 6, step = (last.left - first.right - gap) / 2;
    auto button = [&](int id, const char* text, int x, int y, int w, int h, DWORD style = BS_OWNERDRAW) {
        return CreateWindowExA(0, "Button", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
                               x, y, w, h, dialog, HMENU(id), ProgramInstance, nullptr);
    };
    if (!button(IDCANCEL, "GUI:Cancel", apply.left, 2*apply.top - apply.bottom - gap,
                apply.right - apply.left, apply.bottom - apply.top) ||
        !button(previous, "Prev", first.right + gap, first.top, step-gap, first.bottom-first.top) ||
        !button(next, "Next", first.right + gap + step, first.top, step-gap, first.bottom-first.top))
        return false;
    SetDlgItemTextA(dialog, save, "GUI:Save");
    for (int id : {save, shuffle, repeat}) {
        auto child = GetDlgItem(dialog, id);
        SetWindowLongA(child, GWL_STYLE, GetWindowLongA(child, GWL_STYLE) | WS_TABSTOP);
    }
    CheckDlgButton(dialog, repeat, Options.IsScoreRepeat);
    CheckDlgButton(dialog, shuffle, !Options.IsScoreRepeat && Options.IsScoreShuffle);

    original = {Options.ScoreVolume, Options.SoundVolume, Options.VoiceVolume};
    int i = 0;
    for (const auto& c : channels) {
        auto rect = bounds(dialog, c.slider);
        if (!CreateWindowExA(0, "Static", "", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                             rect.right+10, rect.top, 70, rect.bottom-rect.top,
                             dialog, HMENU(c.label), ProgramInstance, nullptr) ||
            !button(c.button, c.text, options.left, tracks.top + slot*i, options.right-options.left,
                    slot-gap, BS_RADIOBUTTON)) return false;
        const int value = std::lround(original[i++] * 100.f);
        SendDlgItemMessageA(dialog, c.slider, TBM_SETRANGE, FALSE, MAKELPARAM(0, 100));
        SendDlgItemMessageA(dialog, c.slider, TBM_SETPOS, TRUE, value);
        percent(dialog, c.label, value);
        const auto& items = audio->items();
        EnableWindow(GetDlgItem(dialog, c.button),
                     std::any_of(items.begin(), items.end(), [&](const Item& a) { return a.kind == c.kind; }));
    }
    library = audio;
    window = dialog;
    applied = false;
    SetWindowLongPtrA(window, GWLP_USERDATA, LONG_PTR(this));
    select(audio->items().empty() ? Kind::music : audio->items().front().kind);
    return true;
}

void OptionsDialog::select(Kind kind)
{
    stop();
    category = kind;
    for (const auto& c : channels) CheckDlgButton(window, c.button, kind == c.kind);
    auto box = GetDlgItem(window, list);
    SendMessageA(box, LB_RESETCONTENT, 0, 0);
    const auto& items = library->items();
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i].kind != kind) continue;
        const auto label = display(items[i]);
        auto row = SendMessageA(box, LB_ADDSTRING, 0, LPARAM(label.c_str()));
        if (row >= 0) SendMessageA(box, LB_SETITEMDATA, row, i);
    }
    const int count = SendMessageA(box, LB_GETCOUNT, 0, 0);
    for (int id : {list, start, previous, next}) EnableWindow(GetDlgItem(window, id), count > 0);
    for (int id : {shuffle, repeat}) EnableWindow(GetDlgItem(window, id), kind == Kind::music && count > 0);
    if (count > 0) {
        SendMessageA(box, LB_SETCURSEL, 0, 0);
        SetDlgItemTextA(window, prompt, "Enter to preview   /   Esc to cancel");
    } else {
        SetDlgItemTextA(window, prompt, "No audio available   /   Volume settings still work");
    }
}

void OptionsDialog::play(int row)
{
    const auto index = SendDlgItemMessageA(window, list, LB_GETITEMDATA, row, 0);
    if (index < 0 || std::size_t(index) >= library->items().size()) return;
    stop();
    SendDlgItemMessageA(window, list, LB_SETCURSEL, row, 0);
    if (!library->play(index)) {
        SetDlgItemTextA(window, prompt, "Cannot play selection");
        return;
    }
    preview = row;
    EnableWindow(GetDlgItem(window, halt), TRUE);
    auto text = "Playing   /   " + display(library->items()[index]);
    SetDlgItemTextA(window, prompt, text.c_str());
}

void OptionsDialog::stop()
{
    if (preview >= 0) library->stop(category);
    preview = -1;
    EnableWindow(GetDlgItem(window, halt), FALSE);
    SetDlgItemTextA(window, prompt, "Preview stopped");
}

void OptionsDialog::poll()
{
    if (!window || Library::current() != library) return;
    library->poll();
    if (preview < 0 || library->playing(category)) return;
    if (category == Kind::music && checked(window, repeat)) {
        play(preview);
    } else if (category == Kind::music && checked(window, shuffle)) {
        const int count = SendDlgItemMessageA(window, list, LB_GETCOUNT, 0, 0);
        play(count > 1 ? (preview + 1 + SDL_rand(count - 1)) % count : preview);
    } else stop();
}

void OptionsDialog::finish(bool apply)
{
    if (library == Library::current()) {
        if (preview >= 0) library->stop(category);
        if (apply) {
            Options.Set_Repeat(checked(window, repeat));
            Options.Set_Shuffle(checked(window, shuffle));
        } else {
            int i = 0;
            for (const auto& c : channels) library->volume(c.kind, original[i++]);
        }
    }
    if (IsWindow(window)) SetWindowLongPtrA(window, GWLP_USERDATA, 0);
    preview = -1;
    window = nullptr;
    applied = apply;
}

bool OptionsDialog::command(int id, int notification)
{
    if (id == list && notification == LBN_DBLCLK) id = start;
    else if (notification != BN_CLICKED) return false;

    if (id == save || id == IDCANCEL) {
        auto* result = reinterpret_cast<int*>(GetWindowLongA(window, DWL_USER));
        finish(id == save);
        if (result) *result = back;
    } else if (id == repeat || id == shuffle) {
        if (checked(window, id)) CheckDlgButton(window, id == repeat ? shuffle : repeat, BST_UNCHECKED);
    } else if (id == halt) {
        stop();
    } else if (id == start || id == IDOK || id == previous || id == next) {
        int row = SendDlgItemMessageA(window, list, LB_GETCURSEL, 0, 0);
        int count = SendDlgItemMessageA(window, list, LB_GETCOUNT, 0, 0);
        if (row < 0 || count <= 0) return true;
        if (id == previous) row = (row + count - 1) % count;
        if (id == next) row = (row + 1) % count;
        play(row);
    } else {
        for (const auto& c : channels) if (id == c.button) {
            select(c.kind);
            return true;
        }
        return false;
    }
    return true;
}

INT_PTR CALLBACK OptionsDialog::process(HWND dialog, UINT msg, WPARAM w, LPARAM l)
{
    if (auto rc = OwnerDraw::Default_Dialog_Proc(dialog, msg, w, l)) return rc;
    auto* self = reinterpret_cast<OptionsDialog*>(GetWindowLongPtrA(dialog, GWLP_USERDATA));
    if (!self || self->library != Library::current()) return FALSE;
    if (msg == WM_DESTROY) {
        self->finish(false);
        return FALSE;
    }
    if (msg == WM_COMMAND) return self->command(LOWORD(w), HIWORD(w));
    if (msg == WM_HSCROLL) {
        for (const auto& c : channels) if (GetDlgItem(dialog, c.slider) == HWND(l)) {
            const int value = SendMessageA(HWND(l), TBM_GETPOS, 0, 0);
            percent(dialog, c.label, value);
            self->library->volume(c.kind, value / 100.f);
            return TRUE;
        }
    }
    return FALSE;
}
} // namespace ra2::audio
