// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <commctrl.h>
#include <imm.h>

using namespace ra2::window;

namespace {
bool hit(POINT p, HWND h)
{
    RECT r;
    return GetWindowRect(h, &r) && p.x >= r.left && p.y >= r.top && p.x < r.right && p.y < r.bottom;
}

HWND adjacent(HWND parent, HWND h, bool back, bool cycle)
{
    auto owner = find(parent);
    if (!owner || owner->children.empty()) return nullptr;
    auto& children = owner->children;
    auto it = std::find(children.begin(), children.end(), h);
    if (it == children.end()) return cycle ? (back ? children.back() : children.front()) : nullptr;
    if (back) return it != children.begin() ? *--it : cycle ? children.back() : nullptr;
    return ++it != children.end() ? *it : cycle ? children.front() : nullptr;
}
HWND child_at(const Window& parent, POINT p, UINT flags, bool input)
{
    for (HWND h : parent.children) {
        auto child = find(h);
        if (!child || ((flags & CWP_SKIPINVISIBLE) && !child->visible)) continue;
        if ((flags & CWP_SKIPDISABLED) && !child->enabled) continue;
        if ((flags & CWP_SKIPTRANSPARENT) && (child->ex & WS_EX_TRANSPARENT)) continue;
        if (input && ((child->kind == Kind::label && !(child->style & SS_NOTIFY)) ||
                      (child->kind == Kind::button && child->button_type() == BS_GROUPBOX))) continue;
        if (hit(p, h)) return h;
    }
    return parent.handle;
}
} // namespace

bool ra2::window::within(HWND owner, HWND hwnd)
{
    for (; hwnd; hwnd = GetParent(hwnd)) if (hwnd == owner) return true;
    return false;
}

void ra2::window::raise_window(HWND hwnd, HWND after)
{
    auto parent = find(GetParent(hwnd));
    auto& windows = parent ? parent->children : desktop().popups;
    auto it = std::find(windows.begin(), windows.end(), hwnd);
    if (it == windows.end() || after == hwnd) return;
    windows.erase(it);
    auto position = windows.begin();
    if (after == HWND_BOTTOM) position = windows.end();
    else if (after != HWND_TOP && after != HWND_TOPMOST && after != HWND_NOTOPMOST) {
        position = std::find(windows.begin(), windows.end(), after);
        if (position != windows.end()) ++position;
    }
    windows.insert(position, hwnd);
    desktop().refresh = true;
}

HWND WINAPI GetParent(HWND h) { auto w = find(h); return w ? w->parent : nullptr; }
HMENU WINAPI GetMenu(HWND h) { auto w = find(h); return w && !w->parent ? w->menu : nullptr; }
HWND WINAPI GetTopWindow(HWND h)
{
    if (!h) return desktop().top.load();
    auto w = find(h);
    return w && !w->children.empty() ? w->children.front() : nullptr;
}

HWND WINAPI GetWindow(HWND h, UINT which)
{
    HWND parent = GetParent(h);
    auto owner = find(parent);
    switch (which) {
    case GW_OWNER: return parent;
    case GW_CHILD: return GetTopWindow(h);
    case GW_HWNDNEXT: case GW_HWNDPREV: return adjacent(parent, h, which == GW_HWNDPREV, false);
    case GW_HWNDFIRST: return GetTopWindow(parent);
    case GW_HWNDLAST: return owner && !owner->children.empty() ? owner->children.back() : nullptr;
    default: return nullptr;
    }
}

HWND WINAPI ChildWindowFromPointEx(HWND h, POINT p, UINT flags)
{
    auto w = find(h);
    if (!w || !ClientToScreen(h, &p) || !hit(p, h)) return nullptr;
    return child_at(*w, p, flags, false);
}

HWND WINAPI WindowFromPoint(POINT p)
{
    auto& d = desktop();
    HWND cur = d.modal ? d.modal : d.top.load();
    if (!d.modal) for (auto popup : d.popups) {
        if (IsWindowVisible(popup) && IsWindowEnabled(popup) && hit(p, popup)) { cur = popup; break; }
    }
    if (!IsWindowVisible(cur) || !IsWindowEnabled(cur) || !hit(p, cur)) return nullptr;
    while (auto w = find(cur)) {
        HWND child = child_at(*w, p, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT, true);
        if (child == cur) break;
        cur = child;
    }
    return cur;
}

BOOL WINAPI EnumChildWindows(HWND h, WNDENUMPROC proc, LPARAM arg)
{
    auto w = find(h);
    if (!w || !proc) return FALSE;
    const auto children = w->children;
    for (auto child : children) {
        if (!find(child)) continue;
        if (!proc(child, arg)) return FALSE;
        if (find(child) && !EnumChildWindows(child, proc, arg)) return FALSE;
    }
    return TRUE;
}

int WINAPI GetClassNameA(HWND h, char* result, int n)
{
    auto w = find(h);
    if (!w || !result || n < 1) return 0;
    return std::min(n-1, std::snprintf(result, n, "%s", w->name.c_str()));
}

LONG_PTR WINAPI GetWindowLongPtrA(HWND h, int i)
{
    auto w = find(h);
    if (!w) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    switch (i) {
    case GWLP_ID: return LONG_PTR(w->menu);
    case GWL_STYLE: return w->style;
    case GWL_EXSTYLE: return w->ex;
    case GWLP_HINSTANCE: return LONG_PTR(w->instance);
    case GWLP_WNDPROC: return LONG_PTR(w->proc);
    case GWLP_HWNDPARENT: return LONG_PTR(w->parent);
    case DWLP_DLGPROC: if (w->kind == Kind::dialog) return LONG_PTR(w->dialog);
                     [[fallthrough]];
    default: {
        auto it = w->extra.find(i);
        return it == w->extra.end() ? 0 : it->second;
    }
    }
}

LONG_PTR WINAPI SetWindowLongPtrA(HWND h, int i, LONG_PTR value)
{
    auto w = find(h);
    if (!w) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    const auto old = GetWindowLongPtrA(h, i);
    switch (i) {
    case GWLP_ID: {
        w->menu = HMENU(value);
        // OwnerDraw replaces a visible Edit with a ListBox, hides the old
        // control and swaps their IDs. Preserve the text-input behavior.
        auto parent = find(w->parent);
        if (parent && value && w->kind == Kind::list && !w->template_id) {
            for (HWND item : parent->children) {
                auto edit = find(item);
                if (!edit || edit->kind != Kind::edit || edit->visible || edit->enabled ||
                    edit->template_id != unsigned(value)) continue;
                w->resource = edit->resource;
                w->template_id = edit->template_id;
                w->owner_edit = true;
                w->edit_style = edit->style;
                w->limit = edit->limit;
                w->wide_limit = edit->wide_limit;
                break;
            }
        }
        break;
    }
    case GWL_STYLE:
        w->style = value;
        w->visible = value & WS_VISIBLE;
        w->enabled = !(value & WS_DISABLED);
        desktop().refresh = true;
        changed(*w);
        break;
    case GWL_EXSTYLE: w->ex = value; break;
    case GWLP_HINSTANCE: w->instance = HINSTANCE(value); break;
    case GWLP_WNDPROC: w->proc = WNDPROC(value); break;
    case GWLP_HWNDPARENT: SetLastError(ERROR_NOT_SUPPORTED); return 0;
    case DWLP_DLGPROC:
        if (w->kind == Kind::dialog) { w->dialog = DLGPROC(value); break; }
        [[fallthrough]];
    default: w->extra[i] = value; break;
    }
    return old;
}

#ifdef _WIN64
// GWL_STYLE / GWL_EXSTYLE are still 32 bits. Store window procedures,
// handles and dialog results through the pointer-sized entry points.
LONG WINAPI GetWindowLongA(HWND h, int i)
{
    return static_cast<LONG>(GetWindowLongPtrA(h, i));
}

LONG WINAPI SetWindowLongA(HWND h, int i, LONG value)
{
    return static_cast<LONG>(SetWindowLongPtrA(h, i, value));
}
#endif

DWORD WINAPI GetWindowContextHelpId(HWND h) { auto w = find(h); return w ? w->help : 0; }
int WINAPI GetDlgCtrlID(HWND h) { return GetWindowLongA(h, GWL_ID); }

HWND WINAPI GetDlgItem(HWND h, int id)
{
    auto parent = find(h);
    if (parent) for (auto child : parent->children) if (GetDlgCtrlID(child) == id) return child;
    return nullptr;
}

BOOL WINAPI CheckDlgButton(HWND h, int id, UINT state)
{
    HWND child = GetDlgItem(h, id);
    if (child) SendMessageA(child, BM_SETCHECK, state, 0);
    return child != nullptr;
}

UINT WINAPI IsDlgButtonChecked(HWND h, int id) { return SendDlgItemMessageA(h, id, BM_GETCHECK, 0, 0); }

LRESULT WINAPI SendDlgItemMessageA(HWND h, int id, UINT msg, WPARAM w, LPARAM l)
{
    return SendMessageA(GetDlgItem(h, id), msg, w, l);
}

HWND WINAPI GetNextDlgTabItem(HWND h, HWND current, BOOL back)
{
    auto w = find(h);
    if (!w) return nullptr;
    HWND owner_button = nullptr;
    for (size_t i = 0; i < w->children.size(); ++i) {
        current = adjacent(h, current, back, true);
        // WM_INITDIALOG runs before ShowWindow on the dialog itself.
        auto child = find(current);
        if (!child || !child->visible || !child->enabled) continue;
        if (child->style & WS_TABSTOP) return current;
        // Several legacy menus contain only owner-drawn buttons without
        // WS_TABSTOP. Give their native fallback a keyboard order too.
        if (!owner_button && child->kind == Kind::button && child->button_type() == BS_OWNERDRAW)
            owner_button = current;
    }
    return owner_button;
}

int WINAPI MessageBoxA(HWND, LPCSTR text, LPCSTR title, UINT flags)
{
    if (!text) text = "";
    if (!title) title = "ra2";
    std::fprintf(stderr, "%s: %s\n", title, text);
    const unsigned type = flags & MB_TYPEMASK;
    const int fallback = type == MB_YESNO ? IDNO : type == MB_OK ? IDOK : IDCANCEL;
    if (!desktop().sdl || !driver() || !std::strcmp(driver(), "dummy")) return fallback;
    const SDL_MessageBoxButtonData ok{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, IDOK, "OK"};
    const SDL_MessageBoxButtonData yes{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, IDYES, "Yes"};
    const SDL_MessageBoxButtonData no{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, IDNO, "No"};
    const SDL_MessageBoxButtonData cancel{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, IDCANCEL, "Cancel"};
    SDL_MessageBoxButtonData buttons[3]{ok, cancel};
    int n = type == MB_OK ? 1 : 2;
    if (type == MB_YESNO || type == MB_YESNOCANCEL) {
        buttons[0] = yes;
        buttons[1] = no;
        if (type == MB_YESNOCANCEL) buttons[n++] = cancel;
    } else if (type == MB_RETRYCANCEL) buttons[0] = {0, IDRETRY, "Retry"};
    const SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, desktop().sdl, title, text, n, buttons, nullptr};
    int result = fallback;
    return SDL_ShowMessageBox(&box, &result) && result >= 0 ? result : fallback;
}

int WINAPI MessageBoxIndirectA(MSGBOXPARAMSA* data)
{
    return data ? MessageBoxA(data->hwndOwner, data->lpszText, data->lpszCaption, data->dwStyle) : 0;
}

// Linux has no corresponding Win32 icon resource.
void WINAPI InitCommonControls() {}
HICON WINAPI LoadIconA(HINSTANCE, LPCSTR) { SetLastError(ERROR_RESOURCE_NAME_NOT_FOUND); return nullptr; }

// Stopping SDL text input need not generate an empty preedit. Let the
// main window retire its own composition state even if no commit follows.
static void cancel_game_preedit()
{
    auto& d = desktop();
    d.game_text.cursor = 0;
    auto main = find(d.top);
    if (!main || main->preedit.empty()) return;
    main->preedit.clear();
    SendMessageA(main->handle, WM_IME_ENDCOMPOSITION, 0, 0);
}

// The original in-game message line is drawn directly on the battlefield.
// Unlike edit controls it borrows the main window's input context for the
// duration of Add_Edit / Remove_Edit.
void ra2::window::update_game_text()
{
    auto& d = desktop();
    auto& input = d.game_text;
    if (!d.sdl || !d.top) return;
    const bool wanted = input.associated && input.open && GetFocus() == d.top && !d.suspended && !d.modal;
    if (wanted == input.active) return;
    if (wanted) {
        text_area(input.bounds, input.caret);
        input.active = SDL_StartTextInput(d.sdl);
    } else {
        input.active = false;
        SDL_StopTextInput(d.sdl);
        cancel_game_preedit();
    }
}

HIMC WINAPI ImmGetContext(HWND h)
{
    auto& d = desktop();
    return h && h == d.top && d.game_text.associated ? reinterpret_cast<HIMC>(h) : nullptr;
}

HIMC WINAPI ImmAssociateContext(HWND h, HIMC context)
{
    auto& d = desktop();
    if (!h || h != d.top || (context && context != reinterpret_cast<HIMC>(h))) return nullptr;
    const auto previous = ImmGetContext(h);
    d.game_text.associated = d.game_text.open = context != nullptr;
    update_game_text();
    return previous;
}

BOOL WINAPI ImmSetCompositionWindow(HIMC context, LPCOMPOSITIONFORM form)
{
    auto& d = desktop();
    if (!context || context != ImmGetContext(d.top) || !form || form->dwStyle != CFS_RECT ||
        !d.game_text.active || !text_area(form->rcArea, form->ptCurrentPos.x)) return FALSE;
    d.game_text.bounds = form->rcArea;
    d.game_text.caret = form->ptCurrentPos.x;
    return TRUE;
}

LONG WINAPI ImmGetCompositionStringA(HIMC context, DWORD what, void* buffer, DWORD size)
{
    auto& d = desktop();
    auto main = find(d.top);
    if (!context || context != ImmGetContext(d.top) || !main || !d.game_text.active) return IMM_ERROR_NODATA;
    const auto& text = main->preedit;
    if (what == GCS_CURSORPOS) return d.game_text.cursor;
    if (what != GCS_COMPSTR) return IMM_ERROR_NODATA;
    if (!buffer || !size) return LONG(text.size());
    // The engine converts the result from UTF-8 into 256 UTF-16 units.
    // End at a whole character, leaving space for its terminating zero.
    const char* start = text.c_str();
    const char* end = start;
    int units = 0;
    while (*end) {
        auto next = end;
        auto ch = SDL_StepUTF8(&next, nullptr);
        units += ch > 0xffff ? 2 : 1;
        if (units > 255 || size_t(next - start) > size) break;
        end = next;
    }
    std::memcpy(buffer, start, end - start);
    return LONG(end - start);
}

BOOL WINAPI ImmNotifyIME(HIMC context, DWORD action, DWORD index, DWORD)
{
    auto& d = desktop();
    if (!context || context != ImmGetContext(d.top) || action != NI_COMPOSITIONSTR || index != CPS_CANCEL)
        return FALSE;
    const bool cleared = !d.game_text.active || SDL_ClearComposition(d.sdl);
    cancel_game_preedit();
    return cleared;
}

BOOL WINAPI ImmSetOpenStatus(HIMC context, BOOL enable)
{
    auto& d = desktop();
    if (!context || context != ImmGetContext(d.top)) return FALSE;
    d.game_text.open = enable != FALSE;
    update_game_text();
    return TRUE;
}

int WINAPI GetWindowTextA(HWND h, char* text, int size)
{
    if (size <= 0) return 0;
    return SendMessageA(h, WM_GETTEXT, size, LPARAM(text));
}
int WINAPI GetWindowTextLengthA(HWND h)
{
    // The game's direct WM_GETTEXTLENGTH reports UTF-16 units. The A
    // accessor must instead size the UTF-8 buffer used by GetWindowTextA.
    if (auto c = find(h); c && c->owner_edit && !c->native()) return c->title.size();
    return SendMessageA(h, WM_GETTEXTLENGTH, 0, 0);
}
BOOL WINAPI SetWindowTextA(HWND h, const char* text) { return SendMessageA(h, WM_SETTEXT, 0, LPARAM(text)); }
UINT WINAPI GetDlgItemTextA(HWND h, int id, char* text, int size)
{
    return GetWindowTextA(GetDlgItem(h, id), text, size);
}
BOOL WINAPI SetDlgItemTextA(HWND parent, int id, const char* text)
{
    return SendDlgItemMessageA(parent, id, WM_SETTEXT, 0, LPARAM(text));
}
HWND WINAPI ChildWindowFromPoint(HWND parent, POINT pt)
{
    return ChildWindowFromPointEx(parent, pt, 0);
}
BOOL WINAPI RedrawWindow(HWND h, const RECT* r, HRGN, UINT flags)
{
    if (flags & RDW_VALIDATE) return ValidateRect(h, r);
    if (flags & RDW_INVALIDATE) InvalidateRect(h, r, flags & RDW_ERASE);
    if (flags & RDW_UPDATENOW) return UpdateWindow(h);
    return find(h) != nullptr;
}
DWORD WINAPI ImmGetCandidateListA(HIMC, DWORD, CANDIDATELIST*, DWORD) { return 0; }

// The WOL tree view uses Win32 image lists. There is no native tree-view drag image.
BOOL WINAPI ImageList_BeginDrag(HIMAGELIST, int, int, int) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
BOOL WINAPI ImageList_Destroy(HIMAGELIST) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
BOOL WINAPI ImageList_DragEnter(HWND, int, int) { return FALSE; }
BOOL WINAPI ImageList_DragMove(int, int) { return FALSE; }
BOOL WINAPI ImageList_DragShowNolock(BOOL) { return FALSE; }
void WINAPI ImageList_EndDrag() {}
