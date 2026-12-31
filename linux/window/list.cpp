// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "resource_ids.h"
#include <cstring>

namespace ra2::window {
// The SDL window clips popups. Use the same side of the control for
// drawing and mouse input, including negative y coordinates above it.
RECT combo_rows(const Window& combo, RECT field)
{
    const int height = std::min(combo.rows(), std::max(1, int(combo.items.size()))) * combo.row_height;
    RECT screen{};
    if (GetWindowRect(desktop().top, &screen) && field.bottom + height > screen.bottom &&
        field.top - screen.top > screen.bottom - field.bottom) {
        field.bottom = field.top;
        field.top -= height;
    } else {
        field.top = field.bottom;
        field.bottom += height;
    }
    return field;
}

namespace {
bool multi(const Window& c)
{
    return !c.combo() && (c.style & (LBS_MULTIPLESEL | LBS_EXTENDEDSEL));
}

bool owner_draw(const Window& c)
{
    return c.style & (c.combo() ? CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE
                                : LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE);
}

bool has_strings(const Window& c)
{
    return !owner_draw(c) || (c.style & (c.combo() ? CBS_HASSTRINGS : LBS_HASSTRINGS));
}

// OwnerDraw::ListBoxCtrlProc keeps its own selection and first visible row.
// It handles clicks directly, but forwards keys and the wheel to list_proc.
bool engine_list(const Window& c)
{
    return c.kind == Kind::list && c.resource && !c.native() && !c.owner_edit && owner_draw(c) && !multi(c);
}

bool engine_combo(const Window& c)
{
    return c.combo() && c.resource && !c.native();
}

int page_rows(const Window& c)
{
    // The original list reserves a one-pixel inset at each edge.
    return engine_list(c) ? std::max(1, (c.height() - 2) / c.row_height) : c.rows();
}

int selection(const Window& c)
{
    if (engine_combo(c)) return int(SendMessageA(c.handle, CB_GETCURSEL, 0, 0));
    return engine_list(c) ? int(SendMessageA(c.handle, LB_GETCURSEL, 0, 0)) : c.selected;
}

void set_top(Window& c, int top)
{
    c.top_index = std::clamp(top, 0, std::max(0, int(c.items.size()) - c.rows()));
    changed(c);
}

int select(Window& c, int index, bool user = false)
{
    if (index != -1 && !c.has_item(index)) return -1;
    if (user && !c.combo() && (c.style & LBS_NOSEL)) return -1;
    if (user && engine_combo(c)) {
        // ComboBoxCtrlProc has its own current row. It forwards CB_SETCURSEL
        // here as a programmatic change and leaves notification to the caller.
        if (selection(c) != index) {
            SendMessageA(c.handle, CB_SETCURSEL, index, 0);
            if (index >= 0) notify(c, CBN_SELCHANGE);
        }
        return index;
    }
    if (user && index >= 0 && engine_list(c)) {
        const int top = SendMessageA(c.handle, LB_GETTOPINDEX, 0, 0);
        const int visible = std::clamp(top, index - page_rows(c) + 1, index);
        if (visible != top) SendMessageA(c.handle, LB_SETTOPINDEX, visible, 0);
        // The game's LB_SETCURSEL already notifies its parent.
        if (selection(c) != index) SendMessageA(c.handle, LB_SETCURSEL, index, 0);
        return index;
    }
    bool modified = index != c.selected;
    c.selected = index;
    if (index >= 0) {
        if (multi(c) && user) {
            c.items[index].selected = !c.items[index].selected;
            modified = true;
        }
        if (index < c.top_index) set_top(c, index);
        if (index >= c.top_index + c.rows()) set_top(c, index - c.rows() + 1);
    }
    if (c.combo()) c.title = index == -1 ? "" : c.items[index].text;
    changed(c);
    if (user && modified && (c.combo() || (c.style & LBS_NOTIFY)))
        notify(c, c.combo() ? CBN_SELCHANGE : LBN_SELCHANGE);
    return index;
}

void deleted(const Window& c, int index, LPARAM data)
{
    if (!owner_draw(c)) return;
    auto id = UINT(GetDlgCtrlID(c.handle));
    DELETEITEMSTRUCT info{UINT(c.combo() ? ODT_COMBOBOX : ODT_LISTBOX), id, UINT(index), c.handle, ULONG_PTR(data)};
    SendMessageA(c.parent, WM_DELETEITEM, id, LPARAM(&info));
}

void clear(Window& c)
{
    std::vector<Item> old;
    old.swap(c.items);
    c.top_index = 0;
    c.selected = c.saved_index = -1;
    if (c.combo()) c.title.clear();
    for (int i = int(old.size()) - 1; i >= 0; --i) deleted(c, i, old[i].data);
    if (!c.destroying) changed(c);
}

void dropdown(Window& c, bool open, bool accept = true)
{
    if (c.dropped == open) return;
    c.dropped = open;
    if (open) {
        c.saved_index = selection(c);
        SetCapture(c.handle);
        notify(c, CBN_DROPDOWN);
    } else {
        if (GetCapture() == c.handle) ReleaseCapture();
        if (!accept) select(c, c.saved_index, engine_combo(c));
        notify(c, accept ? CBN_SELENDOK : CBN_SELENDCANCEL);
        notify(c, CBN_CLOSEUP);
    }
    changed(c);
}

int row_at(const Window& c, LPARAM l)
{
    int x = SHORT(LOWORD(l)), y = SHORT(HIWORD(l));
    if (c.combo()) {
        RECT field{};
        if (!GetWindowRect(c.handle, &field)) return -1;
        y -= combo_rows(c, field).top - field.top;
    }
    if (x < 0 || x >= c.width() || y < 0 || y >= c.rows() * c.row_height) return -1;
    int i = c.top_index + y / c.row_height;
    return c.has_item(i) ? i : -1;
}

// Source dialogs use narrow and UTF-16 variants of find, find-exact,
// select, insert, append and get-text. Map those to ordinary control calls.
void owner_messages(const Window& c, UINT& msg, bool& wide)
{
    if (!c.native()) return;
    if (c.combo() && msg >= 0x4b8 && msg <= 0x4c3) {
        constexpr UINT messages[] = {CB_FINDSTRING, CB_FINDSTRINGEXACT, CB_SELECTSTRING,
                                     CB_INSERTSTRING, CB_ADDSTRING, CB_GETLBTEXT};
        wide = msg >= 0x4be;
        msg = messages[(msg - 0x4b8) % 6];
    } else if (!c.combo() && msg >= 0x4c4 && msg <= 0x4cd) {
        constexpr UINT messages[] = {LB_FINDSTRING, LB_FINDSTRINGEXACT, LB_SELECTSTRING,
                                     LB_INSERTSTRING, LB_ADDSTRING};
        wide = msg >= 0x4c9;
        msg = messages[(msg - 0x4c4) % 5];
    } else if (!c.combo() && msg >= 0x4b3 && msg <= 0x4b7 && msg != 0x4b4) {
        wide = msg == 0x4b3 || msg == 0x4b6;
        msg = LB_GETTEXT;
    }
}

LRESULT column_message(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_USER + 166: // OD_ADDCOLUMN
        if (c.combo() || l < 0) return -1;
        c.column_widths[l] = w;
        return l;
    case WM_USER + 167: // OD_REMOVECOLUMN
        if (c.combo() || !c.column_widths.erase(l)) return -1;
        for (auto& item : c.items) item.columns.erase(l);
        changed(c);
        return l;
    case WM_USER + 168: { // OD_SETCELL
        int x = LOWORD(w), row = HIWORD(w);
        if (c.combo() || !c.has_item(row) || !l) return -1;
        // The original save and load callbacks still submit dates when
        // no skin has installed the usual OD_ADDCOLUMN registrations.
        if (!c.column_widths.count(x) && c.resource != IDD_MISSION_SAVE &&
            c.resource != IDD_MISSION_LOAD && c.resource != IDD_MISSION_DELETE) return -1;
        CellText cell{};
        std::memcpy(&cell, reinterpret_cast<const void*>(l), sizeof(cell));
        if ((cell.type == 1 && cell.text) || cell.hint) {
            auto& column = c.items[row].columns[x];
            column.text = cell.type == 1 && cell.text ? utf8(LPARAM(cell.text)) : std::string{};
            column.hint = cell.hint ? utf8(LPARAM(cell.hint)) : std::string{};
        } else c.items[row].columns.erase(x);
        changed(c);
        return x;
    }
    case WM_USER + 173: { // OD_GETCELLTIP: client pixel coordinates, not a row number
        if (!l || c.combo() || c.row_height <= 0) return 0;
        const int row = c.top_index + HIWORD(w) / c.row_height;
        if (!c.has_item(row)) return 0;
        const auto& columns = c.items[row].columns;
        auto column = columns.upper_bound(LOWORD(w));
        if (column == columns.begin()) return 0;
        --column;
        auto registered = c.column_widths.upper_bound(LOWORD(w));
        if (registered != c.column_widths.begin() && (--registered)->first > column->first) return 0;
        const auto& hint = column->second.hint;
        utf16(hint,l,hint.size()+1);
        return hint.empty();
    }
    }
    return -1;
}
} // namespace

// ListBoxCtrlProc stores the original label in a private WinNode and calls
// the standard control with a lossy single-byte copy. Retain the display
// label while the original argument is still available. Never change
// LB_GETITEMDATA or the narrow strings that the game uses internally.
void owner_list_message(Window& c, UINT msg, WPARAM w, LPARAM l, LRESULT result)
{
    if (c.resource != IDD_MISSION_SAVE && c.resource != IDD_MISSION_LOAD &&
        c.resource != IDD_MISSION_DELETE && c.resource != IDD_OPT_KEYBOARD) return;
    if (msg == WM_USER + 166 || msg == WM_USER + 167 || msg == WM_USER + 168) {
        if (result >= 0) column_message(c, msg, w, l);
    } else if (c.combo() ? msg == 0x4c1 || msg == 0x4c2 : msg == 0x4cc || msg == 0x4cd) {
        if (l && c.has_item(result)) c.items[result].owner_text = utf8(l);
    } else if (msg == LB_SETCURSEL && (int(w) == -1 || c.has_item(w))) {
        c.selected = int(w);
    } else if (msg == LB_SETTOPINDEX) {
        c.top_index = std::clamp(int(w), 0, std::max(0, int(c.items.size()) - page_rows(c)));
    }
}

LRESULT list_proc(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    const auto h = c.handle;
    const int index = int(w);
    const int count = c.items.size();
    bool wide = false;
    owner_messages(c, msg, wide);
    switch (msg) {
    case WM_GETDLGCODE:
        if (c.dropped && (w == VK_RETURN || w == VK_ESCAPE)) return DLGC_WANTMESSAGE;
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_NCDESTROY: case LB_RESETCONTENT: case CB_RESETCONTENT:
        clear(c);
        return 0;
    case LB_GETCOUNT: case CB_GETCOUNT: return count;
    case LB_GETCURSEL: case CB_GETCURSEL: return c.selected;
    case LB_SETCURSEL: case CB_SETCURSEL: return select(c, index);
    case LB_GETITEMDATA: case CB_GETITEMDATA:
        return c.has_item(index) ? c.items[index].data : -1;
    case LB_SETITEMDATA: case CB_SETITEMDATA:
        if (!c.has_item(index)) return -1;
        c.items[index].data = l;
        return 0;
    case WM_USER + 166: case WM_USER + 167: case WM_USER + 168: case WM_USER + 173:
        return c.native() ? column_message(c, msg, w, l) : -1;
    case LB_INSERTSTRING: case LB_ADDSTRING: case CB_INSERTSTRING: case CB_ADDSTRING: {
        const bool append = msg == LB_ADDSTRING || msg == CB_ADDSTRING;
        int pos = append || index == -1 ? count : index;
        if (pos < 0 || pos > count) return -1;
        Item item;
        if (has_strings(c)) {
            if (!l) return -1;
            item.wide = wide;
            item.text = wide ? utf8(l) : reinterpret_cast<const char*>(l);
            if (append && (c.style & (c.combo() ? CBS_SORT : LBS_SORT))) {
                auto it = std::upper_bound(c.items.begin(), c.items.end(), item,
                    [](const Item& a, const Item& b) { return strcasecmp(a.text.c_str(), b.text.c_str()) < 0; });
                pos = it - c.items.begin();
            }
        } else item.data = l;
        c.items.insert(c.items.begin() + pos, std::move(item));
        if (c.selected >= pos) ++c.selected;
        if (c.saved_index >= pos) ++c.saved_index;
        changed(c);
        return pos;
    }
    case CB_DELETESTRING: case LB_DELETESTRING: {
        if (!c.has_item(index)) return -1;
        const auto data = c.items[index].data;
        c.items.erase(c.items.begin() + index);
        if (c.selected == index) select(c, -1);
        else if (c.selected > index) --c.selected;
        if (c.saved_index == index) c.saved_index = -1;
        else if (c.saved_index > index) --c.saved_index;
        set_top(c, c.top_index);
        deleted(c, index, data);
        return c.items.size();
    }
    case LB_GETTEXTLEN: case LB_GETTEXT: case CB_GETLBTEXTLEN: case CB_GETLBTEXT: {
        if (!c.has_item(index)) return -1;
        const auto& item = c.items[index];
        const bool output = msg == LB_GETTEXT || msg == CB_GETLBTEXT;
        if (!has_strings(c)) {
            if (output && l) *reinterpret_cast<LPARAM*>(l) = item.data;
            return sizeof(LPARAM);
        }
        if (wide) return utf16(item.text, l, item.text.size() + 1);
        if (output && l) std::memcpy(reinterpret_cast<char*>(l), item.text.c_str(), item.text.size() + 1);
        return item.text.size();
    }
    case 0x4cf: case 0x4d0: return c.has_item(index) && c.items[index].wide;
    case LB_FINDSTRING: case LB_FINDSTRINGEXACT: case LB_SELECTSTRING:
    case CB_FINDSTRING: case CB_FINDSTRINGEXACT: case CB_SELECTSTRING: {
        if (!l || !has_strings(c)) return -1;
        const std::string query = wide ? utf8(l) : reinterpret_cast<const char*>(l);
        const bool exact = msg == LB_FINDSTRINGEXACT || msg == CB_FINDSTRINGEXACT;
        const int start = c.has_item(index) ? index : -1;
        for (int n = 1; n <= count; ++n) {
            int i = (start + n) % count;
            auto& text = c.items[i].text;
            if ((!exact || query.size() == text.size()) &&
                !strncasecmp(query.c_str(), text.c_str(), query.size()))
                return msg == LB_SELECTSTRING || msg == CB_SELECTSTRING ? select(c, i) : i;
        }
        return -1;
    }
    case LB_GETSEL:
        if (!c.has_item(index)) return -1;
        return multi(c) ? c.items[index].selected : c.selected == index;
    case LB_SETSEL:
        if (!multi(c) || (l != -1 && !c.has_item(l))) return -1;
        if (l == -1) for (auto& row : c.items) row.selected = w != 0;
        else c.items[l].selected = w != 0;
        changed(c);
        return 0;
    case LB_SELITEMRANGE:
        if (!multi(c) || !c.has_item(LOWORD(l)) || !c.has_item(HIWORD(l))) return -1;
        for (int i = LOWORD(l); i <= HIWORD(l); ++i) c.items[i].selected = w != 0;
        changed(c);
        return 0;
    case LB_GETSELCOUNT: case LB_GETSELITEMS: {
        if (!multi(c) || (msg == LB_GETSELITEMS && !l && w)) return -1;
        int chosen = 0;
        for (int i = 0; i < count; ++i) if (c.items[i].selected) {
            if (msg == LB_GETSELITEMS) {
                if (chosen >= index) break;
                reinterpret_cast<int*>(l)[chosen] = i;
            }
            ++chosen;
        }
        return chosen;
    }
    case LB_GETTOPINDEX: case CB_GETTOPINDEX: return c.top_index;
    case LB_SETTOPINDEX: case CB_SETTOPINDEX: set_top(c, index); return 0;
    case LB_GETITEMHEIGHT: case CB_GETITEMHEIGHT:
        return c.combo() && index == -1 ? c.field_height - 4 : c.row_height;
    case LB_SETITEMHEIGHT: case CB_SETITEMHEIGHT:
        if (l < 1 || l > 255) return -1;
        if (c.combo() && index == -1) c.field_height = l + 4;
        else c.row_height = l;
        set_top(c, c.top_index);
        return 0;
    case LB_GETITEMRECT: {
        if (!l || !c.has_item(index)) return -1;
        const int top = (index - c.top_index) * c.row_height;
        SetRect(reinterpret_cast<RECT*>(l), 0, top, c.width(), top + c.row_height);
        return 0;
    }
    case LB_ITEMFROMPOINT: {
        int i = row_at(c, l);
        return MAKELRESULT(i, i == -1);
    }
    case 0x4e8: return row_at(c, l);
    case CB_GETDROPPEDCONTROLRECT: {
        RECT* r = reinterpret_cast<RECT*>(l);
        if (!GetWindowRect(h, r)) return FALSE;
        if (c.dropped) {
            const auto list = combo_rows(c, *r);
            r->top = std::min(r->top, list.top);
            r->bottom = std::max(r->bottom, list.bottom);
        } else {
            r->bottom = r->top + c.height();
        }
        return TRUE;
    }
    case CB_GETDROPPEDSTATE: return c.dropped;
    case CB_SHOWDROPDOWN: dropdown(c, w); return TRUE;
    case CB_LIMITTEXT: c.limit = w ? w : 32767; return TRUE;
    case WM_KILLFOCUS: case WM_CAPTURECHANGED:
        if (c.dropped) dropdown(c, false, false);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        SetFocus(h);
        const int i = row_at(c, l);
        if (c.combo()) {
            if (!c.dropped) dropdown(c, true);
            else if (i == -1) dropdown(c, false, false);
        } else if (i >= 0) {
            if (msg == WM_LBUTTONDBLCLK && (c.style & LBS_NOTIFY)) notify(c, LBN_DBLCLK);
            else select(c, i, true);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (c.dropped && row_at(c, l) >= 0) {
            select(c, row_at(c, l), true);
            dropdown(c, false);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        int direction = SHORT(HIWORD(w)) > 0 ? -1 : 1;
        if (c.combo() && !c.dropped && count)
            select(c, std::clamp(selection(c) + direction, 0, count - 1), true);
        else if (engine_list(c)) {
            const int top = SendMessageA(h, LB_GETTOPINDEX, 0, 0);
            SendMessageA(h, LB_SETTOPINDEX, std::max(0, top + direction * 3), 0);
        }
        else set_top(c, c.top_index + direction * 3);
        return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        if (c.combo()) {
            if (w == VK_F4 || (msg == WM_SYSKEYDOWN && (w == VK_DOWN || w == VK_UP))) {
                dropdown(c, !c.dropped);
                return 0;
            }
            if (c.dropped && (w == VK_ESCAPE || w == VK_RETURN)) {
                dropdown(c, false, w == VK_RETURN);
                return 0;
            }
        }
        if (!count) return 0;
        int i = selection(c);
        switch (w) {
        case VK_UP: case VK_LEFT: --i; break;
        case VK_DOWN: case VK_RIGHT: ++i; break;
        case VK_HOME: i = 0; break;
        case VK_END: i = count - 1; break;
        case VK_PRIOR: i -= page_rows(c); break;
        case VK_NEXT: i += page_rows(c); break;
        case VK_SPACE: if (multi(c)) select(c, i, true); return 0;
        default: return 0;
        }
        select(c, std::clamp(i, 0, count - 1), true);
        return 0;
    }
    case WM_CHAR:
        if (w > 32 && w < 127) {
            const char key[2] = {char(w), 0};
            int i = list_proc(c, LB_FINDSTRING, selection(c), LPARAM(key));
            if (i >= 0) select(c, i, true);
        }
        return 0;
    }
    return DefWindowProcA(h, msg, w, l);
}
} // namespace ra2::window
