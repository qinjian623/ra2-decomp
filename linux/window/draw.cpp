// SPDX-License-Identifier: GPL-3.0-or-later
// The engine replaces the window procedure for skinned controls. Draw the
// standard RC controls while their built-in procedures are still in use.
// Supply missing glyphs in skinned file and keyboard dialogs as needed.
#include "internal.h"
#include "../font/localization.h"
#include "resource_ids.h"
#include <commctrl.h>
#include <cctype>
#include <cstring>

namespace ra2::window {
namespace {
ControlFont* font = nullptr;
struct ButtonImages {
    HWND dialog = nullptr;
    SDL_Texture* sheet = nullptr;
    int width = 0, height = 0;

    bool draw(SDL_Renderer* renderer, const Window& c, int x, int y, int w, int h) const
    {
        if (!sheet || c.parent != dialog || !c.enabled) return false;
        const SDL_FRect source{0, c.pressed ? float(height) : 0.f, float(width), float(height)};
        const SDL_FRect dest{float(x),float(y),float(w),float(h)};
        return SDL_RenderTexture(renderer, sheet, &source, &dest);
    }
};
ButtonImages buttons;
using Color = unsigned;
constexpr Color panel = 0x101c27, frame = 0x41596b, face = 0x233949, field = 0x0b151e;
constexpr Color ink = 0xe4edf2, muted = 0x8ba3b2, line = 0x668698, accent = 0x72dec8;
constexpr Color selected = 0x285e69, highlight = 0xffcc78;

void color(SDL_Renderer* r, Color c)
{
    SDL_SetRenderDrawColor(r, c >> 16, c >> 8, c, 255);
}

std::string caption(const std::string& raw, bool game_dialog)
{
    if (raw.empty() || raw == "GUI:Blank") return {};
    bool label = raw.compare(0, 4, "GUI:") == 0;
    std::string_view value = raw;
    if (font || (label && game_dialog)) {
        auto translation = font ? font->translate(raw) : i18n::lookup(raw);
        if (!translation.empty()) {
            value = translation;
            label = false;
        }
    }
    std::string text;
    for (size_t i = label ? 4 : 0; i < value.size(); ++i) {
        unsigned char ch = value[i];
        if (ch == '&' && i + 1 < value.size()) {
            if (value[i + 1] == '&') ++i;
            else continue;
        }
        if (label && i > 4 && std::isupper(ch) &&
            (std::islower(static_cast<unsigned char>(value[i-1])) ||
             (i + 1 < value.size() && std::islower(static_cast<unsigned char>(value[i+1])))))
            text += ' ';
        text += char(ch);
    }
    return text;
}

// Translate fixed choices without changing file names in list boxes or
// stripping literal ampersands from entries supplied by the user.
std::string choice(const Window& c, const std::string& raw)
{
    if (c.resource == IDD_MISSION_SAVE && GetDlgCtrlID(c.handle) == IDC_MISSION_SAVE_LIST &&
        (raw == "MISSING:'TXT_EMPTY_SLOT'" || raw == "***FATAL*** String Manager failed to initilaized properly")) {
        const auto label = i18n::lookup("TXT_EMPTY_SLOT");
        return label.empty() ? "Empty slot" : std::string(label);
    }
    // IDC_KEY_COMMANDS is the list of fixed keyboard commands. Other
    // lists may hold arbitrary file names, track titles or player names.
    if (c.combo() || GetDlgCtrlID(c.handle) == IDC_KEY_COMMANDS) {
        auto value = font ? font->translate(raw) : i18n::lookup(raw);
        if (!value.empty()) return std::string(value);
    }
    return raw;
}

std::string binding_name(const Window& c)
{
    int mods = HIBYTE(c.position);
    std::string binding;
    if (mods & HOTKEYF_CONTROL) binding += "Ctrl+";
    if (mods & HOTKEYF_SHIFT) binding += "Shift+";
    if (mods & HOTKEYF_ALT) binding += "Alt+";
    char name[32]{};
    GetKeyNameTextA(MapVirtualKeyA(LOBYTE(c.position), MAPVK_VK_TO_VSC) << 16, name, sizeof(name));
    binding += name;
    return binding;
}

bool draw_owner_text(const Window& c)
{
    auto substitute = [](const std::string& text) {
        if (text.empty()) return false;
        return font ? font->uses_fallback(text) : i18n::measure_control(text) > 0;
    };
    if (c.owner_edit) return !c.preedit.empty() || c.anchor != c.caret || substitute(c.title);
    if (c.kind == Kind::label && (c.template_id == IDC_MSGBOX_TEXT || c.briefing_text())) {
        // Embedded line breaks are layout instructions, not missing glyphs.
        std::string_view lines = c.title;
        while (!lines.empty()) {
            const auto br = lines.find_first_of("\r\n");
            auto line = lines.substr(0, br);
            if (i18n::measure_control(line) > 0 && (!font || font->uses_fallback(line))) return true;
            if (br == lines.npos) break;
            lines.remove_prefix(br + 1);
        }
        return false;
    }
    if (c.resource != IDD_MISSION_SAVE && c.resource != IDD_MISSION_LOAD &&
        c.resource != IDD_MISSION_DELETE && c.resource != IDD_OPT_KEYBOARD) return false;
    if (c.kind == Kind::hotkey) return c.position && substitute(binding_name(c));
    if (c.kind != Kind::list && !c.combo()) return false;
    const int first = c.combo() ? c.selected : c.top_index;
    const int end = std::min(int(c.items.size()), first + (c.combo() ? 1 : c.rows()));
    for (int i = first; i >= 0 && i < end; ++i) {
        const auto& label = c.items[i].display();
        if (substitute(label) || choice(c, label) != label) return true;
    }
    return false;
}

enum class Align { left, middle, right };

int text_width(std::string_view value)
{
    if (value.empty()) return 0;
    int width = font ? font->measure(value) : -1;
    if (width < 0) width = i18n::measure_control(value);
    return width >= 0 ? width : int(SDL_utf8strnlen(value.data(), value.size())) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
}

// Long save descriptions often differ only by a date or sequence number
// at the end. Keep both ends in the list, without changing the stored text.
std::string slot_label(const std::string& value, int width)
{
    if (width <= 0 || text_width(value) <= width) return value;
    const char* start = value.c_str();
    const char* tail = start + value.size();
    for (int i = 0; i < 4 && tail > start; ++i) SDL_StepBackUTF8(start, &tail);
    std::string ending = std::string("...") + tail;
    if (tail == start || text_width(ending) >= width) return value;
    auto prefix = start;
    while (prefix < tail) {
        auto next = prefix;
        if (!SDL_StepUTF8(&next, nullptr) || text_width(std::string(start, next) + ending) > width)
            break;
        prefix = next;
    }
    return std::string(start, prefix) + ending;
}

struct Painter {
    SDL_Renderer* r;
    int x, y, width, height;

    void box(int left, int top, int w, int h, Color fill, bool outline = false) const
    {
        if (w < 1 || h < 1) return;
        const SDL_FRect rect{float(x + left), float(y + top), float(w), float(h)};
        color(r, fill);
        if (outline) SDL_RenderRect(r, &rect);
        else SDL_RenderFillRect(r, &rect);
    }

    void border(Color c) const { box(0, 0, width, height, c, true); }
    void fill(Color c) const { box(0, 0, width, height, c); }

    void text(const std::string& value, int left, int top, int space, Color c,
              Align align = Align::left) const
    {
        if (value.empty() || space < 1) return;
        int length = text_width(value);
        int start = left;
        if (align == Align::middle) start += std::max(0, (space - length) / 2);
        if (align == Align::right) start += std::max(0, space - length);
        color(r, c);
        if (font && font->draw(r, value, x + start, y + top, space)) return;
        if (i18n::draw(r, value, x + start, y + top, space)) return;
        if (length <= space) SDL_RenderDebugText(r, x + start, y + top, value.c_str());
        else {
            const auto* p = value.c_str();
            for (int n = space / SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE; n && *p; --n)
                SDL_StepUTF8(&p, nullptr);
            SDL_RenderDebugText(r, x + start, y + top, value.substr(0, p - value.c_str()).c_str());
        }
    }

    void rows(const Window& c) const
    {
        fill(field);
        const int count = c.items.size();
        const int visible = std::min(c.rows(), count - c.top_index);
        const bool multi = !c.combo() && (c.style & (LBS_MULTIPLESEL | LBS_EXTENDEDSEL));
        for (int i = 0; i < visible; ++i) {
            const int index = c.top_index + i;
            const auto& item = c.items[index];
            const int top = c.row_height * i;
            const bool chosen = multi ? item.selected : index == c.selected;
            if (chosen) box(1, top, width - 2, c.row_height, selected);
            int right = width - 5;
            int baseline = top + (c.row_height - 8)/2;
            for (auto col = item.columns.rbegin(); col != item.columns.rend(); ++col) {
                const auto& [x, column] = *col;
                const auto& value = column.text;
                if (x >= width || value.empty()) continue;
                const int start = std::max(5, std::min(x, right - text_width(value)));
                text(value, start, baseline, right - start, chosen ? accent : muted);
                right = start - 6;
            }
            auto label = choice(c, item.display());
            if (c.resource == IDD_MISSION_SAVE || c.resource == IDD_MISSION_LOAD || c.resource == IDD_MISSION_DELETE)
                label = slot_label(label, right - 5);
            text(label, 5, baseline, right - 5, chosen ? accent : ink);
        }
        if (visible > 0 && count > visible) {
            int thumb = std::max(3, int(int64_t(height-2)*visible/count));
            int offset = int(int64_t(height-2-thumb) * c.top_index / (count-visible));
            box(width-5, offset+1, 4, thumb, line);
        }
        border(GetFocus() == c.handle ? accent : frame);
    }

    // Respect explicit line breaks in confirmation prompts. Wrap on spaces
    // when possible and advance by a full UTF-8 character in unspaced text.
    void message(std::string_view value, Color fg, int backdrop) const
    {
        if (backdrop) box(0, 0, width, backdrop, panel);
        for (int y = 5; !value.empty() && y + 11 <= height; y += 17) {
            if (backdrop && y + 11 > backdrop) box(0, y-3, width, 17, panel);
            text(std::string(take_line(value, width)), 0, y, width, fg);
        }
    }

    void control(const Window& c) const
    {
        const bool focus = GetFocus() == c.handle;
        const bool game_dialog = c.resource == IDD_MISSION_SAVE || c.resource == IDD_MISSION_LOAD ||
                                 c.resource == IDD_MISSION_DELETE || c.resource == IDD_OPT_KEYBOARD ||
                                 c.resource == 268 || c.resource == 147;
        const int middle = (height - 8) / 2;
        Color fg = !c.enabled ? muted : c.pressed ? highlight : ink;
        Color edge = !c.enabled ? frame : focus ? accent : line;
        switch (c.owner_edit ? Kind::edit : c.kind) {
        case Kind::dialog:
            // Leave DirectDraw's video or map preview visible under full
            // page dialogs. Text-less static placeholders stay transparent.
            if ((c.style & WS_POPUP) || GetDlgItem(c.handle, IDC_MSGBOX_TEXT)) {
                fill(panel);
                border(line);
            } else if (!desktop().texture) fill(panel);
            break;
        case Kind::button:
            if (c.button_type() == BS_GROUPBOX) {
                box(0, 5, width, height-5, frame, true);
                const auto title = caption(c.title, game_dialog);
                if (!title.empty()) box(5, 0, text_width(title)+6, 10, panel);
                text(title, 8, 0, width-16, muted);
            } else if (c.toggle()) {
                int size = std::min(height-2, 13), top = (height-size) / 2;
                box(1, top, size, size, field);
                box(1, top, size, size, edge, true);
                if (c.checked) box(4, top+3, size-6, size-6, c.enabled ? accent : line);
                text(caption(c.title, game_dialog), size+7, middle, width-size-8, fg);
            } else {
                const bool picture = buttons.draw(r, c, x, y, width, height);
                if (!picture) {
                    fill(c.pressed ? selected : c.enabled ? face : panel);
                    border(edge);
                }
                if (focus) box(1, 1, 3, height-2, accent);
                const auto title = caption(c.title, game_dialog);
                const int dx = picture && c.pressed ? 2 : 0;
                const int dy = c.pressed ? (picture ? 4 : 1) : 0;
                if (picture) text(title, 4+dx, middle+dy+1, width-6, 0, Align::middle);
                text(title, 3+dx, middle+dy, width-6, fg, Align::middle);
            }
            break;
        case Kind::label: {
            if (c.briefing_text()) {
                message(c.title, fg, c.native() ? 0 : c.height());
                break;
            }
            if (c.template_id == IDC_MSGBOX_TEXT) {
                // A prompt is followed by the literal save description.
                // Treat '&' and 'GUI:' there as data, never as menu markup.
                auto split = c.title.find_first_of("\r\n");
                auto value = caption(c.title.substr(0, split), game_dialog);
                if (split != std::string::npos) value.append(c.title, split);
                message(value, fg, c.native() ? 0 : c.height());
                break;
            }
            auto value = caption(c.template_title && (c.title.rfind("MISSING:", 0) == 0 ||
                                 c.title.rfind("***FATAL", 0) == 0) ? c.template_title : c.title, game_dialog);
            const auto style = c.style & SS_TYPEMASK;
            auto alignment = style == SS_RIGHT ? Align::right : style == SS_CENTER ? Align::middle : Align::left;
            if (!value.empty()) text(value, 0, middle, width, fg, alignment);
            break;
        }
        case Kind::edit: {
            fill(field);
            border(edge);
            const auto style = c.owner_edit ? c.edit_style : c.style;
            const bool password = style & ES_PASSWORD;
            if (focus && !password && !c.preedit.empty()) {
                const auto view = edit_preview(c);
                box(4 + view.caret, middle-2, view.marked_end - view.caret, 12, selected);
                text(view.line, 4, middle, width-8, fg);
                box(4 + view.begin, middle+9, view.end - view.begin, 1, highlight);
                box(4 + view.caret, middle-2, 1, 12, highlight);
                break;
            }
            const auto visible = std::string_view(c.title).substr(c.offset);
            auto value = password ? std::string(SDL_utf8strnlen(visible.data(), visible.size()), '*')
                                  : std::string(visible);
            auto column = [&](size_t index) {
                return index < c.offset ? 0 : edit_width(c, visible, index - c.offset);
            };
            if (focus && c.anchor != c.caret) {
                int begin = column(std::min(c.anchor, c.caret)), end = column(std::max(c.anchor, c.caret));
                box(4 + begin, middle-2, end-begin, 12, selected);
            }
            text(value, 4, middle, width-8, fg);
            if (focus && !(style & ES_READONLY)) box(4 + column(c.caret), middle-2, 1, 12, highlight);
            break;
        }
        case Kind::list: rows(c); break;
        case Kind::combo:
            fill(field);
            text(choice(c, c.has_item(c.selected) ? c.items[c.selected].display() : c.title),
                 4, middle, width-22, fg);
            box(width-17, 1, 16, height-2, face);
            text(c.dropped ? "^" : "v", width-17, middle, 16, accent, Align::middle);
            border(edge);
            break;
        case Kind::progress: case Kind::slider: case Kind::scroll: {
            const int64_t span = std::max<int64_t>(1, int64_t(c.maximum) - c.minimum);
            const int64_t value = int64_t(c.position) - c.minimum;
            const bool vertical = c.style & (c.kind == Kind::scroll ? SBS_VERT : TBS_VERT);
            if (c.kind == Kind::progress) {
                fill(field);
                box(1, 1, int(value * (width-2) / span), height-2, accent);
                border(frame);
            } else if (vertical) {
                box(width/2-2, 0, 4, height, frame);
                box(1, int(value * (height-12) / span), width-2, 12, edge);
            } else {
                const int offset = int(value * (width-12) / span);
                box(0, height/2-2, width, 4, frame);
                box(0, height/2-2, offset, 4, selected);
                box(offset, 1, 12, height-2, focus ? highlight : edge);
                box(offset+5, 4, 2, height-8, field);
            }
            break;
        }
        case Kind::hotkey: {
            fill(field);
            border(edge);
            text(binding_name(c), 4, middle, width-8, fg);
            break;
        }
        default: break;
        }
    }
};

void paint(HWND h, const RECT& clip, const POINT& origin, bool dropdown = false)
{
    auto c = find(h);
    if (!c || !c->visible || !c->redraw) return;
    RECT bounds, overlap;
    if (!GetWindowRect(h, &bounds)) return;
    if (dropdown) bounds = combo_rows(*c, bounds);
    if (c->kind == Kind::label && c->template_id == IDC_MSGBOX_TEXT &&
        c->title.find_first_of("\r\n") != std::string::npos) {
        // A 79-character description may require a fourth line. Paint
        // into free space only, keeping button bounds and hit tests intact.
        LONG bottom = clip.bottom;
        if (auto parent = find(c->parent)) {
            for (auto sibling : parent->children) {
                RECT other;
                if (sibling != h && IsWindowVisible(sibling) && GetWindowRect(sibling, &other) &&
                    other.top >= bounds.bottom && other.left < bounds.right && other.right > bounds.left)
                    bottom = std::min(bottom, other.top);
            }
        }
        bounds.bottom = std::max(bounds.bottom, bottom - 2);
    }
    if (!IntersectRect(&overlap, &bounds, &clip)) return;
    const bool render = c->native() || draw_owner_text(*c);
    // Engine-drawn controls have no keyboard focus indicator. Draw it on
    // the final frame so changing the focus never alters a cached button.
    const bool mark = !dropdown && !render && GetFocus() == h && c->kind != Kind::dialog &&
                      c->enabled && (c->skirmish_setup() || c->confirmation() ||
                      (c->resource == IDD_MAPGEN_FS && c->template_id == 1411 && (c->style & WS_TABSTOP)));
    if (mark || render || !c->text_runs.empty()) {
        auto r = desktop().renderer;
        SDL_Rect local{overlap.left-origin.x, overlap.top-origin.y,
                       overlap.right-overlap.left, overlap.bottom-overlap.top};
        SDL_SetRenderClipRect(r, &local);
        Painter painter{r, bounds.left-origin.x, bounds.top-origin.y,
                         bounds.right-bounds.left, bounds.bottom-bounds.top};
        if (dropdown) painter.rows(*c);
        else {
            if (render) painter.control(*c);
            auto rgb = [](COLORREF bgr) -> Color {
                return (GetRValue(bgr) << 16) | (GetGValue(bgr) << 8) | GetBValue(bgr);
            };
            for (const auto& [point, run] : c->text_runs) {
                auto [x, y] = point;
                if (run.opaque) painter.box(x, y, text_width(run.value),
                                            run.height, rgb(run.background));
                painter.text(run.value, x, y, painter.width - x, rgb(run.ink));
            }
            if (mark) painter.box(0, 0, painter.width, painter.height, accent, true);
        }
    }
    if (!dropdown) for (auto it = c->children.rbegin(); it != c->children.rend(); ++it)
        paint(*it, overlap, origin);
}
} // namespace

std::string_view take_line(std::string_view& value, int width)
{
    size_t end = 0, space = 0, previous = 0;
    while (end < value.size() && value[end] != '\n' && value[end] != '\r') {
        const char* current = value.data() + end;
        size_t remaining = value.size() - end;
        const auto code = SDL_StepUTF8(&current, &remaining);
        const size_t next = current - value.data();
        if (next <= end) {
            value = {};
            return {};
        }
        if (text_width(value.substr(0, next)) > width && end) {
            // Keep Chinese punctuation with the preceding character.
            if (previous && std::u32string_view(U"。，、：；！？）》」”’").find(code) != std::u32string_view::npos)
                end = previous;
            else if (space) end = space;
            break;
        }
        if (code >= 0x3000) space = 0;
        if (value[end] == ' ') space = end;
        previous = end;
        end = next;
    }
    const auto result = value.substr(0, end);
    value.remove_prefix(end);
    while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
    if (!value.empty() && value.front() == '\r') value.remove_prefix(1);
    if (!value.empty() && value.front() == '\n') value.remove_prefix(1);
    return result;
}

int edit_width(const Window& edit, std::string_view line, size_t bytes)
{
    const auto prefix = line.substr(0, bytes);
    if (prefix.empty()) return 0;
    if ((edit.owner_edit ? edit.edit_style : edit.style) & ES_PASSWORD)
        return text_width(std::string(SDL_utf8strnlen(prefix.data(), prefix.size()), '*'));
    // The optional CJK font renders the whole mixed line. Measuring an
    // isolated ASCII prefix would switch back to the default fixed pitch.
    if (bytes < line.size() && (!font || font->uses_fallback(line))) {
        int suffix = i18n::measure_control(line.substr(bytes));
        if (suffix > 0) {
            int full = i18n::measure_control(line);
            if (full >= suffix) return full - suffix;
        }
    }
    return text_width(prefix);
}

ControlFont* set_control_font(ControlFont* replacement)
{
    auto previous = font;
    font = replacement;
    desktop().refresh = true;
    return previous;
}

void clear_button_images(HWND dialog)
{
    if (!buttons.sheet || (dialog && buttons.dialog != dialog)) return;
    SDL_DestroyTexture(buttons.sheet);
    buttons = {};
    desktop().refresh = true;
}

bool set_button_images(HWND dialog, const std::uint32_t* pixels, int width, int height)
{
    auto& d = desktop();
    if (!d.renderer || !find(dialog) || !pixels || width < 1 || width > 800 ||
        height < 1 || height > 600) return false;
    auto* sheet = SDL_CreateTexture(d.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC,
                                    width, height * 2);
    if (!sheet) return false;
    if (!SDL_UpdateTexture(sheet, nullptr, pixels, width * 4) ||
        !SDL_SetTextureScaleMode(sheet, SDL_SCALEMODE_NEAREST) ||
        !SDL_SetTextureBlendMode(sheet, SDL_BLENDMODE_BLEND)) {
        SDL_DestroyTexture(sheet);
        return false;
    }
    clear_button_images();
    buttons = {dialog, sheet, width, height};
    d.refresh = true;
    return true;
}

void draw_controls()
{
    auto& d = desktop();
    auto top = find(d.top);
    if (!top || (!top->native() && top->children.empty() && top->text_runs.empty() &&
                 d.popups.empty())) return;
    auto r = d.renderer;
    RECT screen;
    if (!r || !GetWindowRect(d.top, &screen)) return;
    SDL_Rect previous{};
    Uint8 red, green, blue, alpha;
    bool clipped = SDL_RenderClipEnabled(r);
    SDL_GetRenderClipRect(r, &previous);
    SDL_GetRenderDrawColor(r, &red, &green, &blue, &alpha);
    const POINT origin{screen.left, screen.top};
    paint(d.top, screen, origin);
    for (auto it = d.popups.rbegin(); it != d.popups.rend(); ++it) paint(*it, screen, origin);
    if (auto drop = find(GetCapture()); drop && drop->dropped && IsWindowVisible(drop->handle))
        paint(drop->handle, screen, origin, true);
    SDL_SetRenderClipRect(r, clipped ? &previous : nullptr);
    SDL_SetRenderDrawColor(r, red, green, blue, alpha);
}
} // namespace ra2::window
