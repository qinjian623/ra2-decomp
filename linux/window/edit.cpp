// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "resource_ids.h"
#include <cctype>
#include <cstring>

namespace ra2::window {
// Both the owner-drawn chat line and edit controls use game coordinates.
// SDL positions the input method in window units, including letterbox margins.
bool text_area(const RECT& bounds, LONG x)
{
    auto* window = desktop().sdl;
    float left, top, right, bottom, cursor, y;
    if (!window || bounds.right <= bounds.left || bounds.bottom <= bounds.top ||
        !to_window(bounds.left, bounds.top, &left, &top) ||
        !to_window(bounds.right, bounds.bottom, &right, &bottom) ||
        !to_window(std::clamp(x, bounds.left, bounds.right), bounds.top, &cursor, &y)) return false;
    const SDL_Rect area{int(left), int(top), std::max(1, int(right - left)), std::max(1, int(bottom - top))};
    const int offset = std::clamp(int(cursor - left), 0, area.w);
    SDL_Rect previous{};
    int old_cursor = 0;
    if (SDL_GetTextInputArea(window, &previous, &old_cursor) &&
        SDL_RectsEqual(&area, &previous) && offset == old_cursor) return true;
    return SDL_SetTextInputArea(window, &area, offset);
}

void set_edit_units(HWND edit, unsigned units)
{
    if (auto c = find(edit); c && c->kind == Kind::edit) c->wide_limit = units;
}

bool composing(HWND edit)
{
    auto c = find(edit);
    return c && !c->preedit.empty();
}

std::string utf8(LPARAM wide)
{
    if (!wide) return {};
    auto input = reinterpret_cast<const WCHAR*>(wide);
    const int n = WideCharToMultiByte(CP_UTF8, 0, input, -1, nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string text(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, input, -1, text.data(), n, nullptr, nullptr);
    text.pop_back();
    return text;
}

int utf16(const std::string& text, LPARAM output, size_t capacity)
{
    auto dest = reinterpret_cast<WCHAR*>(output);
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (!dest || !capacity) return n ? n - 1 : 0;
    if (!n) { *dest = 0; return 0; }
    std::vector<WCHAR> temp(n);
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, temp.data(), n);
    size_t written = std::min(capacity - 1, size_t(n - 1));
    if (written && (temp[written - 1] & 0xfc00) == 0xd800) --written;
    std::copy_n(temp.data(), written, dest);
    dest[written] = 0;
    return written;
}

namespace {
// WM_GETTEXTA and EM_GETSEL use byte offsets. Never split a UTF-8 sequence
// when the edit caret moves or a replacement runs up against EM_LIMITTEXT.
size_t boundary(const std::string& s, size_t i)
{
    if (i >= s.size()) return s.size();
    while (i && (s[i] & 0xc0) == 0x80) --i;
    return i;
}

size_t next(const std::string& s, size_t i)
{
    if (i >= s.size()) return s.size();
    while (++i < s.size() && (s[i] & 0xc0) == 0x80) {}
    return i;
}

size_t previous(const std::string& s, size_t i)
{
    return boundary(s, i ? i - 1 : 0);
}

size_t units(std::string_view text)
{
    size_t count = 0;
    auto p = text.data();
    auto bytes = text.size();
    while (bytes) count += SDL_StepUTF8(&p, &bytes) > 0xffff ? 2 : 1;
    return count;
}

// Both edit implementations keep the selection as UTF-8 byte offsets.
// The game limits the text that will remain in the field in UTF-16 units.
size_t available_units(const Window& c)
{
    const std::string_view text = c.title;
    const auto used = units(text.substr(0, std::min(c.anchor, c.caret))) +
                      units(text.substr(std::max(c.anchor, c.caret)));
    return used < c.wide_limit ? c.wide_limit - used : 0;
}

void limit_units(std::string& text, size_t limit)
{
    auto p = text.c_str();
    auto bytes = text.size();
    while (bytes) {
        const size_t start = p - text.c_str();
        const size_t length = SDL_StepUTF8(&p, &bytes) > 0xffff ? 2 : 1;
        if (length > limit) { text.resize(start); return; }
        limit -= length;
    }
}

int position(const Window& c, size_t start, size_t end)
{
    return edit_width(c, std::string_view(c.title).substr(start), end - start);
}

size_t at_pixel(const Window& c, int x)
{
    int left = 4;
    for (size_t i = c.offset; i < c.title.size();) {
        const auto end = next(c.title, i);
        const int right = 4 + position(c, c.offset, end);
        if (x < (left + right) / 2) return i;
        left = right;
        i = end;
    }
    return c.title.size();
}

void input_position(const Window& c)
{
    auto& d = desktop();
    if (GetFocus() != c.handle || !d.sdl || !SDL_TextInputActive(d.sdl)) return;
    POINT pos{};
    if (!ClientToScreen(c.handle, &pos) || !ScreenToClient(d.top, &pos)) return;
    const bool masked = (c.owner_edit ? c.edit_style : c.style) & ES_PASSWORD;
    const int cursor = !masked && !c.preedit.empty() ? edit_preview(c).caret : position(c, c.offset, c.caret);
    text_area({pos.x, pos.y, pos.x + c.width(), pos.y + c.height()},
              pos.x + 4 + cursor);
}

void text_input(Window& c, bool enable)
{
    auto* window = desktop().sdl;
    if (!window || (!c.owner_edit && !c.native())) return;
    if (enable) {
        SDL_StartTextInput(window);
        input_position(c);
    } else {
        c.preedit.clear();
        c.preedit_cursor = c.preedit_end = 0;
        SDL_StopTextInput(window);
    }
}

void move(Window& c, size_t to, bool extend = false)
{
    c.caret = boundary(c.title, to);
    if (!extend) c.anchor = c.caret;
    const int width = std::max(1, c.width() - 9);
    c.offset = boundary(c.title, std::min(c.offset, c.caret));
    // All edit positions are UTF-8 byte offsets. Use the renderer's actual
    // advances for horizontal scrolling and mouse hit testing.
    if (position(c, c.offset, c.caret) > width) {
        c.offset = c.caret;
        while (c.offset && position(c, previous(c.title, c.offset), c.caret) <= width)
            c.offset = previous(c.title, c.offset);
    } else {
        while (c.offset && position(c, previous(c.title, c.offset), c.title.size()) <= width)
            c.offset = previous(c.title, c.offset);
    }
    input_position(c);
    changed(c);
}

size_t available_bytes(const Window& c)
{
    const size_t remaining = c.title.size() - (std::max(c.anchor, c.caret) - std::min(c.anchor, c.caret));
    return c.limit > remaining ? c.limit - remaining : 0;
}

void replace(Window& c, std::string text)
{
    if (c.style & ES_READONLY) return;
    const size_t begin = std::min(c.caret, c.anchor);
    const size_t end = std::max(c.caret, c.anchor);
    const size_t available = available_bytes(c);
    const size_t requested = text.size();
    if (text.size() > available) text.resize(boundary(text, available));
    if (c.wide_limit) limit_units(text, available_units(c));
    if (requested && text.empty()) { notify(c, EN_MAXTEXT); return; }
    if (end == begin && text.empty()) return;
    c.title.replace(begin, end - begin, text);
    move(c, begin + text.size());
    notify(c, EN_UPDATE);
    if (!c.destroying) notify(c, EN_CHANGE);
}

bool lobby_name(const Window& c)
{
    return c.resource == IDD_MPLAYER_GAME_LIST && c.template_id == IDC_YOURNAME;
}

void append(const Window& c, std::string& text, unsigned ch)
{
    if (ch < 32 || ch == 127 || ch > 0x10ffff || (ch >= 0xd800 && ch < 0xe000)) return;
    // The lobby's comma-separated setup string reserves the delimiter.
    if (ch == ',' && lobby_name(c)) return;
    if ((c.style & ES_NUMBER) && (ch < '0' || ch > '9')) return;
    if (ch < 128) {
        if (c.style & ES_UPPERCASE) ch = std::toupper(ch);
        if (c.style & ES_LOWERCASE) ch = std::tolower(ch);
    }
    char bytes[5]{};
    if (SDL_UCS4ToUTF8(ch, bytes)) text += bytes;
}

void insert(Window& c, unsigned ch)
{
    std::string text;
    append(c, text, ch);
    if (!text.empty()) replace(c, std::move(text));
}

void paste(Window& c)
{
    if ((c.style & ES_READONLY) || !c.enabled) return;
    std::unique_ptr<char, decltype(&SDL_free)> data(SDL_GetClipboardText(), SDL_free);
    if (!data) return;
    std::string text;
    const char* p = data.get();
    while (auto ch = SDL_StepUTF8(&p, nullptr)) {
        if (ch == '\r' || ch == '\n') {
            if (!(c.style & ES_MULTILINE)) break;
            if (ch == '\r' && *p == '\n') ++p;
            text += "\r\n";
        } else append(c, text, ch);
        if (text.size() > c.limit || (c.wide_limit && text.size() > c.wide_limit * 4)) break;
    }
    if (!text.empty()) replace(c, std::move(text));
}
} // namespace

// SDL commits may contain several characters. Ignore filtered input just
// as insert() does, but stop at the first character that exceeds a limit.
bool edit_character_fits(const Window& c, unsigned ch)
{
    if (ch < 32 || ch == 127 || ch == 0xffff) return true;
    if (!c.owner_edit) {
        std::string text;
        append(c, text, ch);
        if (text.empty()) return true;
        if (text.size() > available_bytes(c)) return false;
    } else {
        const size_t bytes = ch < 0x80 ? 1 : ch < 0x800 ? 2 : ch < 0x10000 ? 3 : 4;
        if (bytes > available_bytes(c)) return false;
    }
    return !c.wide_limit || available_units(c) >= (ch > 0xffff ? 2u : 1u);
}

// Lay out only the provisional value. The edit keeps its actual selection,
// horizontal scroll and committed text until SDL delivers TEXT_INPUT.
EditPreview edit_preview(const Window& c)
{
    const auto first = std::min(c.anchor, c.caret), last = std::max(c.anchor, c.caret);
    const auto start = std::min(c.offset, first);
    const auto begin = first - start, cursor = begin + c.preedit_cursor;
    std::string line = c.title.substr(start, begin) + c.preedit + c.title.substr(last);
    const int room = std::max(1, c.width() - 9);
    size_t skip = 0;
    if (edit_width(c, line, cursor) > room) {
        skip = cursor;
        while (skip) {
            const auto prev = previous(line, skip);
            if (edit_width(c, std::string_view(line).substr(prev), cursor - prev) > room) break;
            skip = prev;
        }
        line.erase(0, skip);
    }
    auto column = [&](size_t at) {
        return at <= skip ? 0 : std::min(room, edit_width(c, line, at - skip));
    };
    const int left = column(begin), right = column(begin + c.preedit.size());
    const int caret = column(cursor), marked = column(begin + c.preedit_end);
    return {std::move(line), left, right, caret, marked};
}

void refresh_text_area()
{
    auto& d = desktop();
    if (d.game_text.active) text_area(d.game_text.bounds, d.game_text.caret);
    else if (auto c = find(GetFocus()); c && (c->owner_edit || c->kind == Kind::edit)) input_position(*c);
}

LRESULT edit_proc(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    const auto h = c.handle;
    auto& text = c.title;
    const size_t start = std::min(c.anchor, c.caret);
    const size_t end = std::max(c.anchor, c.caret);
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    switch (msg) {
    case WM_GETDLGCODE:
        if (w == VK_RETURN && (c.style & ES_MULTILINE) && (c.style & ES_WANTRETURN))
            return DLGC_WANTMESSAGE;
        return DLGC_WANTARROWS | DLGC_WANTCHARS | DLGC_HASSETSEL;
    case WM_SETTEXT: {
        std::string value(l ? reinterpret_cast<const char*>(l) : "");
        if (c.wide_limit) limit_units(value, c.wide_limit);
        const bool modified = text != value;
        text = std::move(value);
        move(c, text.size());
        if (modified && !(c.style & ES_MULTILINE)) {
            notify(c, EN_UPDATE);
            if (!c.destroying) notify(c, EN_CHANGE);
        }
        return TRUE;
    }
    case EM_GETSEL:
        if (w) *reinterpret_cast<DWORD*>(w) = start;
        if (l) *reinterpret_cast<DWORD*>(l) = end;
        if (start > 0xffff || end > 0xffff) return -1;
        return MAKELRESULT(start, end);
    case EM_SETSEL:
        if (int(w) < 0) move(c, c.caret);
        else {
            c.anchor = boundary(text, w);
            move(c, l < 0 ? text.size() : size_t(l), true);
        }
        return 0;
    case EM_REPLACESEL: replace(c, l ? reinterpret_cast<const char*>(l) : ""); return 0;
    case EM_LIMITTEXT:
        if (lobby_name(c)) {
            // The template also has a fixed 19-byte packet limit.
            c.wide_limit = w;
            return 0;
        }
        // Save_Dialog_Proc repeats the template's UTF-16 limit. Don't also
        // impose it in bytes. An independent byte limit still applies.
        if (c.resource == IDD_MISSION_SAVE && c.template_id == IDC_MISSION_SAVE_DESC && w == c.wide_limit)
            w = 0;
        c.limit = w ? w : 0x7ffffffe;
        return 0;
    case get_edit_limit: return c.wide_limit ? std::min(c.wide_limit, c.limit) : c.limit;
    case EM_SETREADONLY:
        if (w) c.style |= ES_READONLY;
        else c.style &= ~ES_READONLY;
        if (GetFocus() == h) text_input(c, !w);
        changed(c);
        return TRUE;
    case WM_SETFOCUS:
        text_input(c, !(c.style & ES_READONLY));
        notify(c, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        text_input(c, false);
        notify(c, EN_KILLFOCUS);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        SetCapture(h);
        move(c, at_pixel(c, SHORT(LOWORD(l))), shift);
        return 0;
    case WM_LBUTTONDBLCLK:
        c.anchor = 0;
        move(c, text.size(), true);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == h) {
            const int x = SHORT(LOWORD(l));
            // Hit testing starts at the first visible character. Scroll one
            // complete character back when the drag goes beyond the left edge.
            move(c, x < 0 ? previous(text, c.offset) : at_pixel(c, x), true);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h) ReleaseCapture();
        return 0;
    case WM_KEYDOWN:
        switch (w) {
        case VK_INSERT:
            if (shift) paste(c);
            else if (GetKeyState(VK_CONTROL) < 0) SendMessageA(h, WM_COPY, 0, 0);
            break;
        case VK_LEFT: move(c, !shift && start != end ? start : previous(text, c.caret), shift); break;
        case VK_RIGHT: move(c, !shift && start != end ? end : next(text, c.caret), shift); break;
        case VK_HOME: move(c, 0, shift); break;
        case VK_END: move(c, text.size(), shift); break;
        case VK_DELETE:
            if (shift && start != end) return SendMessageA(h, WM_CUT, 0, 0);
            if (start == end) c.anchor = next(text, end);
            replace(c, "");
            break;
        }
        return 0;
    case WM_CHAR:
        if (w == VK_BACK) {
            if (start == end) c.anchor = previous(text, start);
            replace(c, "");
        } else if (w == VK_RETURN && (c.style & ES_MULTILINE)) replace(c, "\r\n");
        else if (w == 1) { c.anchor = 0; move(c, text.size(), true); }
        else if (w == 3) return SendMessageA(h, WM_COPY, 0, 0);
        else if (w == 22) paste(c);
        else if (w == 24) return SendMessageA(h, WM_CUT, 0, 0);
        else insert(c, w);
        return 0;
    case unicode_message:
        if (w == 0xffff) return TRUE;
        insert(c, w);
        return 0;
    case WM_CLEAR: replace(c, ""); return 0;
    case WM_PASTE: paste(c); return 0;
    case WM_COPY: case WM_CUT:
        if (start == end || (c.style & ES_PASSWORD) || (msg == WM_CUT && (c.style & ES_READONLY))) return 0;
        if (SDL_SetClipboardText(text.substr(start, end - start).c_str()) && msg == WM_CUT) replace(c, "");
        return 0;
    }
    return DefWindowProcA(h, msg, w, l);
}

// OwnerDraw replaces a hidden edit with a subclassed list box. Its original
// procedure stores UTF-16 and accepts committed units via WM_USER + 217.
LRESULT owner_edit_proc(Window& c, UINT msg, WPARAM w, LPARAM l)
{
    auto pass = [&](UINT m, WPARAM a = 0, LPARAM b = 0) {
        return CallWindowProcA(c.proc, c.handle, m, a, b);
    };
    const bool readonly = c.edit_style & ES_READONLY;
    // Use the actual owner text, including its length limit and rejected
    // characters. NewEditHandler only exposes the text, not its caret.
    auto refresh = [&](size_t position, bool limited = false) {
        if (c.destroying) return;
        int n = pass(WM_GETTEXTLENGTH);
        if (n < 0 || n > 65535) return;
        std::vector<WCHAR> buffer(n + 1);
        if (n) pass(WM_USER + 179, n + 1, LPARAM(buffer.data()));
        // NewEditHandler truncates both assigned names and existing text
        // by UTF-16 units. Correct its actual buffer before converting it
        // for SDL, so the next insertion can use the remaining slot.
        if (limited && n && size_t(n) == c.wide_limit && (buffer[n - 1] & 0xfc00) == 0xd800) {
            buffer[n - 1] = 0;
            pass(WM_USER + 178, 0, LPARAM(buffer.data()));
        }
        c.title = utf8(LPARAM(buffer.data()));
        move(c, position);
    };
    auto seek = [&](size_t from, size_t to) {
        // The original procedure advances by one UTF-16 unit at a time.
        if (!to) pass(WM_KEYDOWN, VK_HOME);
        else if (to == c.title.size()) pass(WM_KEYDOWN, VK_END);
        else {
            const auto first = std::min(from, to), last = std::max(from, to);
            for (size_t i = units(std::string_view(c.title).substr(first, last - first)); i; --i)
                pass(WM_KEYDOWN, from < to ? VK_RIGHT : VK_LEFT);
        }
    };
    auto erase = [&] {
        if (readonly || c.anchor == c.caret) return;
        const size_t first = std::min(c.anchor, c.caret), last = std::max(c.anchor, c.caret);
        if (c.caret != last) seek(c.caret, last);
        for (size_t i = units(std::string_view(c.title).substr(first, last - first)); i; --i)
            pass(WM_KEYDOWN, VK_BACK);
        refresh(first);
    };
    auto commit = [&](unsigned ch) {
        if (readonly || ch < 32 || ch == 127 || ch > 0x10ffff ||
            (ch >= 0xd800 && ch <= 0xdfff)) return true;
        if (ch == ',' && lobby_name(c)) return true;
        // Erasing the selection sends real backspaces to NewEditHandler.
        // Check that the entire character fits before making any change.
        if (!edit_character_fits(c, ch)) return false;
        erase();
        const size_t start = c.caret;
        const auto old = c.title.size();
        if (ch > 0xffff) {
            ch -= 0x10000;
            pass(WM_USER + 217, 0xd800 + (ch >> 10));
            ch = 0xdc00 + (ch & 1023);
        }
        pass(WM_USER + 217, ch);
        refresh(start);
        if (c.title.size() > old) move(c, start + c.title.size() - old);
        return true;
    };

    if (msg == WM_SETFOCUS) text_input(c, !readonly);
    if (msg == WM_KILLFOCUS) text_input(c, false);
    if (msg == EM_SETREADONLY) {
        if (w) c.edit_style |= ES_READONLY;
        else c.edit_style &= ~ES_READONLY;
        if (GetFocus() == c.handle) text_input(c, !w);
        changed(c);
        return TRUE;
    }
    // The retail procedure explicitly ignores WM_GETTEXT and WM_SETTEXT.
    // Keep the Linux UTF-8 accessors in sync with the UTF-16 game field.
    if (msg == WM_GETTEXT) return DefWindowProcA(c.handle, msg, w, l);
    if (msg == WM_SETTEXT) {
        std::string text(l ? reinterpret_cast<const char*>(l) : "");
        if (c.wide_limit) limit_units(text, c.wide_limit);
        std::vector<WCHAR> wide(text.size() + 1);
        utf16(text, LPARAM(wide.data()), wide.size());
        pass(WM_USER + 178, 0, LPARAM(wide.data()));
        refresh(std::string::npos);
        return TRUE;
    }
    if (msg == WM_USER + 179 || msg == WM_USER + 181) {
        // NewEditHandler always writes its last slot. Avoid a write at -1
        // on a length-only query and omit an incomplete surrogate pair.
        if (!w || !l) return msg == WM_USER + 179 ? pass(WM_GETTEXTLENGTH) : LRESULT(c.title.size());
        auto n = pass(msg, w, l);
        auto* text = reinterpret_cast<WCHAR*>(l);
        if (msg == WM_USER + 179 && n > 0 && (text[n - 1] & 0xfc00) == 0xd800) text[--n] = 0;
        return n;
    }
    if (msg == WM_USER + 178 || msg == WM_USER + 180 || msg == EM_LIMITTEXT) {
        if (msg == EM_LIMITTEXT) c.wide_limit = w;
        const auto result = pass(msg, w, l);
        // EM_LIMITTEXT shortens the original string without moving its
        // caret. Keep it at the same end as the SDL edit after a cut.
        if (msg == EM_LIMITTEXT && !c.destroying && w && units(c.title) > w)
            pass(WM_KEYDOWN, VK_END);
        refresh(std::string::npos, true);
        return result;
    }
    if (msg == WM_CHAR) {
        if (w == 1) { msg = EM_SETSEL; w = 0; l = -1; }
        else if (w == 3) msg = WM_COPY;
        else if (w == 22) msg = WM_PASTE;
        else if (w == 24) msg = WM_CUT;
        else if (w >= 32) { commit(w); return 0; }
    }
    if (msg == unicode_message) {
        if (w == 0xffff) return TRUE;
        commit(w);
        return 0;
    }
    if (msg == WM_KEYDOWN && w == VK_INSERT) {
        if (GetKeyState(VK_SHIFT) < 0) msg = WM_PASTE;
        else if (GetKeyState(VK_CONTROL) < 0) msg = WM_COPY;
    }
    if (msg == WM_KEYDOWN && w == VK_DELETE && c.anchor != c.caret && GetKeyState(VK_SHIFT) < 0)
        msg = WM_CUT;
    if (msg == WM_COPY || msg == WM_CUT) {
        if (c.anchor == c.caret || (c.edit_style & ES_PASSWORD) || (msg == WM_CUT && readonly)) return 0;
        const size_t first = std::min(c.anchor, c.caret), last = std::max(c.anchor, c.caret);
        if (SDL_SetClipboardText(c.title.substr(first, last - first).c_str()) && msg == WM_CUT) erase();
        return 0;
    }
    if (msg == WM_PASTE) {
        if (!c.enabled || readonly) return 0;
        std::unique_ptr<char, decltype(&SDL_free)> data(SDL_GetClipboardText(), SDL_free);
        const char* p = data.get();
        if (p) for (size_t count = 0; count < (c.wide_limit ? c.wide_limit : 65535); ++count) {
            const auto ch = SDL_StepUTF8(&p, nullptr);
            if (!ch || ch == '\n' || ch == '\r') break;
            if (!commit(ch)) break; // Paste only the prefix that fits, like limit_units.
        }
        return 0;
    }
    if (msg == WM_KEYDOWN && (w == VK_BACK || w == VK_DELETE)) {
        if (readonly) return 0;
        if (c.anchor == c.caret)
            c.anchor = w == VK_BACK ? previous(c.title, c.caret) : next(c.title, c.caret);
        erase();
        return 0;
    }
    if (msg == EM_SETSEL || msg == EM_GETSEL || msg == get_edit_limit ||
        (msg == WM_KEYDOWN && (w == VK_LEFT || w == VK_RIGHT || w == VK_HOME || w == VK_END)) ||
        msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_LBUTTONUP ||
        (msg == WM_MOUSEMOVE && GetCapture() == c.handle)) {
        const auto caret = c.caret;
        const auto result = edit_proc(c, msg, w, l);
        if (c.caret != caret) seek(caret, c.caret);
        return result;
    }
    return pass(msg, w, l);
}
} // namespace ra2::window
