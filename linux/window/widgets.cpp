// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include <commctrl.h>
#include <cstring>

namespace ra2::window {
Kind classify(const char* name)
{
    static const struct { const char* name; Kind kind; } names[] = {
        {"#32770", Kind::dialog}, {"Button", Kind::button}, {"Static", Kind::label},
        {"Edit", Kind::edit}, {"ListBox", Kind::list}, {"ComboBox", Kind::combo},
        {TRACKBAR_CLASSA, Kind::slider}, {PROGRESS_CLASSA, Kind::progress},
        {"ScrollBar", Kind::scroll}, {HOTKEY_CLASSA, Kind::hotkey}
    };
    for (auto& c : names) if (!strcasecmp(name, c.name)) return c.kind;
    return Kind::window;
}

namespace {
bool inside(const Window& c, LPARAM l)
{
    const int x = SHORT(LOWORD(l)), y = SHORT(HIWORD(l));
    return x >= 0 && x < c.width() && y >= 0 && y < c.height();
}

void set_pressed(Window& c, bool state)
{
    if (c.pressed == state) return;
    c.pressed = state;
    changed(c);
}

std::vector<HWND> radio_group(const Window& c)
{
    auto parent = find(c.parent);
    if (!parent) return {};
    std::vector<HWND> group;
    bool found = false;
    for (auto h : parent->children) {
        auto item = find(h);
        if (!item) continue;
        if (item->style & WS_GROUP) {
            if (found) break;
            group.clear();
        }
        if (h == c.handle) found = true;
        if (item->kind == Kind::button && item->radio()) group.push_back(h);
    }
    return group;
}

void activate(Window& c)
{
    if (!c.enabled || c.button_type() == BS_GROUPBOX) return;
    switch (c.button_type()) {
    case BS_AUTOCHECKBOX: c.checked = !c.checked; break;
    case BS_AUTO3STATE: c.checked = (c.checked + 1) % 3; break;
    case BS_AUTORADIOBUTTON:
        for (auto h : radio_group(c)) SendMessageA(h, BM_SETCHECK, h == c.handle, 0);
        break;
    }
    changed(c);
    notify(c, BN_CLICKED);
}

LRESULT button_proc(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    const auto h = c.handle;
    switch (msg) {
    case WM_GETDLGCODE:
        if (c.button_type() == BS_GROUPBOX) return DLGC_STATIC;
        if (c.radio()) return DLGC_BUTTON | DLGC_RADIOBUTTON | DLGC_WANTARROWS;
        if (c.toggle()) return DLGC_BUTTON;
        return DLGC_BUTTON | (c.button_type() == BS_DEFPUSHBUTTON ? DLGC_DEFPUSHBUTTON : DLGC_UNDEFPUSHBUTTON);
    case BM_GETCHECK: return c.checked;
    case BM_SETCHECK:
        c.checked = w;
        if (c.radio()) {
            if (w) c.style |= WS_TABSTOP;
            else c.style &= ~WS_TABSTOP;
        }
        changed(c);
        return 0;
    case BM_GETSTATE:
        return c.checked | (c.pressed ? BST_PUSHED : 0) | (GetFocus() == h ? BST_FOCUS : 0);
    case BM_SETSTATE: set_pressed(c, w != 0); return 0;
    case BM_SETSTYLE:
        c.style = (c.style & ~button_mask) | (w & button_mask);
        if (l) changed(c);
        return 0;
    case BM_CLICK: activate(c); return 0;
    case WM_LBUTTONDBLCLK:
        if (c.style & BS_NOTIFY) { notify(c, BN_DOUBLECLICKED); return 0; }
        [[fallthrough]];
    case WM_LBUTTONDOWN:
        if (!c.enabled || c.button_type() == BS_GROUPBOX) return 0;
        SetFocus(h);
        SetCapture(h);
        c.tracking = true;
        set_pressed(c, true);
        return 0;
    case WM_MOUSEMOVE:
        if (c.tracking) set_pressed(c, inside(c, l));
        return 0;
    case WM_LBUTTONUP:
        if (c.tracking) {
            ReleaseCapture();
            if (inside(c, l)) activate(c);
        }
        return 0;
    case WM_CAPTURECHANGED:
        c.tracking = false;
        set_pressed(c, false);
        return 0;
    case WM_KEYDOWN:
        if (w == VK_SPACE && c.enabled) set_pressed(c, true);
        if (c.radio() && w >= VK_LEFT && w <= VK_DOWN) {
            auto group = radio_group(c);
            auto it = std::find(group.begin(), group.end(), h);
            if (it == group.end()) return 0;
            int i = it - group.begin(), count = group.size();
            for (int n = 0; n < count; ++n) {
                i = (i + (w == VK_LEFT || w == VK_UP ? -1 : 1) + count) % count;
                auto item = find(group[i]);
                if (item && item->visible && item->enabled) {
                    SetFocus(item->handle);
                    activate(*item);
                    break;
                }
            }
        }
        return 0;
    case WM_KEYUP:
        if (w == VK_SPACE && c.pressed && !c.tracking) {
            set_pressed(c, false);
            activate(c);
        }
        return 0;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        if (msg == WM_KILLFOCUS && !c.tracking) set_pressed(c, false);
        if (c.style & BS_NOTIFY) notify(c, msg == WM_SETFOCUS ? BN_SETFOCUS : BN_KILLFOCUS);
        return 0;
    }
    return DefWindowProcA(h, msg, w, l);
}

LRESULT hotkey_proc(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN: SetFocus(c.handle); return 0;
    case HKM_GETHOTKEY: return c.position;
    case HKM_SETHOTKEY:
        c.hotkey_cleared = false;
        c.position = LOWORD(w);
        changed(c);
        return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        if (w == VK_SHIFT || w == VK_CONTROL || w == VK_MENU) return 0;
        int modifiers = (GetKeyState(VK_SHIFT) < 0 ? HOTKEYF_SHIFT : 0) |
                        (GetKeyState(VK_CONTROL) < 0 ? HOTKEYF_CONTROL : 0) |
                        (GetKeyState(VK_MENU) < 0 ? HOTKEYF_ALT : 0);
        c.hotkey_cleared = w == VK_BACK || w == VK_DELETE;
        c.position = c.hotkey_cleared ? 0 : MAKEWORD(w, modifiers);
        changed(c);
        notify(c, EN_CHANGE);
        return 0;
    }
    }
    return DefWindowProcA(c.handle, msg, w, l);
}
} // namespace

LRESULT CALLBACK control_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    auto c = find(h);
    if (!c) return 0;
    if (msg == WM_CANCELMODE && GetCapture() == h) ReleaseCapture();
    // The original UI also sends OwnerDraw's paired UTF-16 / narrow text
    // requests before a skin is installed. Subclasses handle their own copy.
    if (c->native()) {
        switch (msg) {
        case 0x4b2: case 0x4b4: {
            c->wide_text = msg == 0x4b2;
            auto value = c->wide_text ? utf8(l) : std::string(l ? reinterpret_cast<char*>(l) : "");
            return SetWindowTextA(h, value.c_str());
        }
        case 0x4b3: if (c->kind != Kind::list) return utf16(c->title, l, w); break;
        case 0x4b5: if (c->kind != Kind::list) return GetWindowTextA(h, reinterpret_cast<char*>(l), w); break;
        case 0x4ce: return c->wide_text;
        }
    }
    switch (c->kind) {
    case Kind::button: return button_proc(*c, msg, w, l);
    case Kind::edit: return edit_proc(*c, msg, w, l);
    case Kind::combo: case Kind::list: return list_proc(*c, msg, w, l);
    case Kind::slider: case Kind::scroll: case Kind::progress: return range_proc(*c, msg, w, l);
    case Kind::hotkey: return hotkey_proc(*c, msg, w, l);
    case Kind::label:
        if (msg == WM_GETDLGCODE) return DLGC_STATIC;
        if ((c->style & SS_NOTIFY) && (msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK))
            return notify(*c, msg == WM_LBUTTONUP ? STN_CLICKED : STN_DBLCLK);
        break;
    default: break;
    }
    return DefWindowProcA(h, msg, w, l);
}

LRESULT range_proc(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    const bool scroll = c.kind == Kind::scroll;
    const bool vertical = c.style & (scroll ? SBS_VERT : TBS_VERT);
    auto set = [&](int64_t value, bool draw = true) {
        int previous = c.position;
        c.position = std::clamp<int64_t>(value, c.minimum, c.maximum);
        if (draw) changed(c);
        return previous;
    };
    auto range = [&](int minimum, int maximum, bool draw = true) {
        c.minimum = minimum;
        c.maximum = std::max(minimum, maximum);
        set(c.position, draw);
    };
    if (c.kind == Kind::progress) {
        auto previous = MAKELONG(c.minimum, c.maximum);
        switch (msg) {
        case PBM_SETRANGE: range(SHORT(LOWORD(l)), SHORT(HIWORD(l))); return previous;
        case PBM_SETRANGE32: range(w, l); return previous;
        case PBM_SETPOS: return set(int(w));
        case PBM_GETPOS: return c.position;
        case PBM_DELTAPOS: return set(int64_t(c.position) + int(w));
        case PBM_SETSTEP: { auto old = c.line; c.line = w; return old; }
        case PBM_STEPIT: return set(int64_t(c.position) + c.line);
        }
        return DefWindowProcA(c.handle, msg, w, l);
    }
    if (scroll) {
        switch (msg) {
        case SBM_GETPOS: return c.position;
        case SBM_SETPOS: return set(int(w), l);
        case SBM_SETRANGE: case SBM_SETRANGEREDRAW: range(w, l, msg == SBM_SETRANGEREDRAW); return 0;
        case SBM_SETSCROLLINFO: {
            auto info = reinterpret_cast<SCROLLINFO*>(l);
            if (!info) return 0;
            if (info->fMask & SIF_PAGE) c.page = info->nPage;
            if (info->fMask & SIF_RANGE) range(info->nMin, info->nMax, w);
            if (info->fMask & SIF_POS) set(info->nPos, w);
            return c.position;
        }
        }
    } else {
        switch (msg) {
        case TBM_GETRANGEMIN: return c.minimum;
        case TBM_GETRANGEMAX: return c.maximum;
        case TBM_GETPOS: return c.position;
        case TBM_SETRANGE: range(SHORT(LOWORD(l)), SHORT(HIWORD(l)), w); return 0;
        case TBM_SETRANGEMIN: range(l, c.maximum, w); return 0;
        case TBM_SETRANGEMAX: range(c.minimum, l, w); return 0;
        case TBM_SETPOS: set(l, w); return 0;
        case TBM_GETLINESIZE: return c.line;
        case TBM_GETPAGESIZE: return c.page;
        case TBM_SETLINESIZE: { auto old = c.line; c.line = l; return old; }
        case TBM_SETPAGESIZE: { auto old = c.page; c.page = l; return old; }
        }
    }
    auto send = [&](int action) {
        SendMessageA(c.parent, vertical ? WM_VSCROLL : WM_HSCROLL,
                     MAKEWPARAM(action, c.position), LPARAM(c.handle));
    };
    switch (msg) {
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        SetFocus(c.handle);
        SetCapture(c.handle);
        c.tracking = true;
        [[fallthrough]];
    case WM_MOUSEMOVE: case WM_LBUTTONUP: {
        if (!c.tracking) return 0;
        int length = std::max(1, (vertical ? c.height() : c.width()) - 12);
        int offset = std::clamp(int(SHORT(vertical ? HIWORD(l) : LOWORD(l))) - 6, 0, length);
        set(c.minimum + ((int64_t(c.maximum) - c.minimum) * offset + length/2) / length);
        if (msg == WM_LBUTTONUP) {
            ReleaseCapture();
            send(TB_THUMBPOSITION);
            send(TB_ENDTRACK);
        } else send(TB_THUMBTRACK);
        return 0;
    }
    case WM_CAPTURECHANGED: c.tracking = false; return 0;
    case WM_MOUSEWHEEL:
        if (SHORT(HIWORD(w)) > 0) { set(int64_t(c.position) + c.line); send(TB_LINEDOWN); }
        else { set(int64_t(c.position) - c.line); send(TB_LINEUP); }
        return 0;
    case WM_KEYDOWN:
        switch (w) {
        case VK_LEFT: case VK_UP: set(int64_t(c.position) - c.line); send(TB_LINEUP); break;
        case VK_RIGHT: case VK_DOWN: set(int64_t(c.position) + c.line); send(TB_LINEDOWN); break;
        case VK_PRIOR: set(int64_t(c.position) - c.page); send(TB_PAGEUP); break;
        case VK_NEXT: set(int64_t(c.position) + c.page); send(TB_PAGEDOWN); break;
        case VK_HOME: set(c.minimum); send(TB_TOP); break;
        case VK_END: set(c.maximum); send(TB_BOTTOM); break;
        }
        return 0;
    }
    return DefWindowProcA(c.handle, msg, w, l);
}
} // namespace ra2::window
