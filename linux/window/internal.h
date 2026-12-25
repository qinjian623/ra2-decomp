// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <SDL3/SDL.h>
#include "window.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ra2::window {
// The Wine headers used by the i386 SDK omit these winuser.h constants.
constexpr UINT unicode_message = 0x0109;
constexpr UINT get_edit_limit = 0x00d5;
constexpr unsigned button_mask = 0x0f;
enum class Kind { window, dialog, button, label, edit, list, combo, slider, progress, scroll, hotkey };
struct Item {
    std::string text;
    LPARAM data = 0;
    bool selected = false, wide = false;
    struct Column { std::string text, hint; };
    std::map<int, Column> columns;
    // Preserve the game's original UTF-16 label as UTF-8 for painting.
    // text still holds the narrow bytes expected by LB_GETTEXT/CB_GETLBTEXT.
    std::string owner_text;
    const std::string& display() const { return owner_text.empty() ? text : owner_text; }
};

// Prefix of OwnerDraw::CellData. The game uses a single-pointer
// WideWstring for text. The engine-linked test checks this layout.
struct CellText { int type; const WCHAR* text; const WCHAR* hint; };

struct TextRun {
    std::string value;
    COLORREF ink, background;
    bool opaque;
    int height;
};

struct Window {
    HWND handle = nullptr;
    HWND parent = nullptr;
    HMENU menu = nullptr;
    WNDPROC proc = DefWindowProcA;
    WNDPROC original = DefWindowProcA;
    HINSTANCE instance = nullptr;
    Kind kind = Kind::window;
    std::string name;
    std::string title, preedit;
    size_t preedit_cursor = 0, preedit_end = 0; // UTF-8 byte offsets inside preedit
    unsigned resource = 0, template_id = 0;
    const char* template_title = nullptr;
    DWORD style = 0, ex = 0;
    bool visible = false, enabled = true, dirty = false, destroying = false, redraw = true;
    RECT rect{}, invalid{};
    bool erase = false;
    std::map<std::pair<int, int>, TextRun> text_runs;
    std::map<int, LONG_PTR> extra;
    UINT checked = 0;
    bool pressed = false, tracking = false, dropped = false;
    bool wide_text = false;
    bool hotkey_cleared = false;
    bool owner_edit = false;
    DWORD edit_style = 0;
    int default_id = IDOK;
    HWND cancel_button = nullptr;
    std::vector<Item> items;
    std::map<int, int> column_widths;
    int selected = -1, top_index = 0, row_height = 16, field_height = 18, saved_index = -1;
    int minimum = 0, maximum = 100, position = 0, line = 1, page = 10;
    size_t limit = 32767, wide_limit = 0, anchor = 0, caret = 0, offset = 0;
    DWORD help = 0;
    DLGPROC dialog = nullptr;
    bool ended = false;
    INT_PTR result = 0;
    std::vector<HWND> children;

    bool native() const { return proc == original && kind != Kind::window; }
    // Restate_Mission sets the text in the original RC dialog at runtime.
    bool briefing_text() const { return resource == 268 && template_id == 1767; }
    // WWMessageBox::Process uses these two templates for choices.
    bool confirmation() const { return resource == 288 || resource == 289; }
    // The Linux base options also use template 258, but hide the speed slider.
    bool skirmish_setup() const {
        return resource == 258 && IsWindowVisible(GetDlgItem(kind == Kind::dialog ? handle : parent, 1321));
    }
    bool has_item(int index) const { return index >= 0 && size_t(index) < items.size(); }
    int height() const { return rect.bottom - rect.top; }
    int width() const { return rect.right - rect.left; }
    bool combo() const { return kind == Kind::combo; }
    bool combo_popup() const { return name == "ComboDropWin"; }
    int rows() const { return std::max(1, (height() - (combo() ? field_height : 0)) / row_height); }
    int button_type() const { return style & button_mask; }
    bool radio() const { return button_type() == BS_RADIOBUTTON || button_type() == BS_AUTORADIOBUTTON; }
    bool toggle() const {
        return radio() || button_type() == BS_CHECKBOX || button_type() == BS_AUTOCHECKBOX ||
               button_type() == BS_3STATE || button_type() == BS_AUTO3STATE;
    }
};

struct Timer {
    HWND handle;
    UINT_PTR id;
    UINT interval;
    TIMERPROC proc;
    Uint64 deadline;
};

struct Desktop {
    bool offscreen = false;
    std::map<std::string, WNDCLASSA> classes;
    std::map<HWND, std::shared_ptr<Window>> windows;
    std::atomic<HWND> top{}, focus{}, capture{}, active{};
    HWND locked = nullptr, modal = nullptr;
    std::vector<HWND> popups;
    bool refresh = false;
    std::atomic<int> x{}, y{};
    std::atomic<bool> has_pointer{};
    std::array<std::atomic<SHORT>, 256> keys{};
    std::array<std::atomic<SHORT>, 256> message_keys{};
    struct GameText {
        bool associated = true, open = false, active = false;
        int cursor = 0;
        RECT bounds{0, 0, 1, 20};
        LONG caret = 0;
        std::array<bool, 256> swallowed{};
    } game_text;
    // Keep the original virtual key across layout and NumLock changes.
    // Only the printable, navigation and numeric keypad blocks use this.
    std::array<BYTE, SDL_SCANCODE_KP_PERIOD + 1> key_by_scan{};
    bool mouse_held() const
    {
        return keys[VK_LBUTTON] < 0 || keys[VK_RBUTTON] < 0 || keys[VK_MBUTTON] < 0;
    }
    struct Wheel {
        HWND target = nullptr;
        SDL_MouseID source = 0;
        double fraction = 0;
    } wheel;
    // A single SDL poll can include several focus changes. Keep hardware
    // focus separate from the state at the current Windows message.
    bool input_active = true, saw_focus = false, suspended = false, fullscreen_chord = false;
    BYTE popup_keys = 0;
    HWND resume_focus = nullptr, resume_active = nullptr;
    std::array<LPARAM, 256> game_keys{};
    std::vector<Timer> timers;
    std::mutex queue_mutex;
    // SDL may return a press, drag and release in a single poll. Choose the
    // recipient as each event is removed, after the previous one set capture.
    struct Message {
        MSG msg;
        bool input, update;
        // A preedit preview or the remaining UTF-8 of one SDL text commit.
        std::string text;
        int marked = 0;
        size_t offset = 0;
    };
    std::deque<Message> queue;
    std::atomic<bool> initialized{};
    bool wayland_gl = false;
    SDL_Window* sdl = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    std::atomic<int> width{800}, height{600};
    unsigned serial = 0;
    unsigned shown = 0;
    int cursor_visible = 0;
    HCURSOR cursor = nullptr;
    struct HotKey { HWND target; int id; UINT modifiers, key; };
    std::vector<HotKey> hotkeys;
    SDL_FPoint window_point{}; // Before rendering scales and letterbox margins.
};

Desktop& desktop();
std::shared_ptr<Window> find(HWND hwnd);
void pump();
void queue(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
void forget_messages(HWND hwnd);
bool combo_popup_key(const MSG& msg, bool dispatch = true);
void close_display();
void update_display_rate();
void update_mouse_grab(bool resized = false);
void center_if_no_pointer();
void update_game_text();
bool text_area(const RECT& bounds, LONG x);
void refresh_text_area();
bool open_display(const char* title, int width, int height);
Kind classify(const char* name);
LRESULT CALLBACK control_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT list_proc(Window&, UINT, WPARAM, LPARAM);
RECT combo_rows(const Window& combo, RECT field);
void owner_list_message(Window&, UINT, WPARAM, LPARAM, LRESULT);
bool edit_character_fits(const Window& edit, unsigned ch);
LRESULT edit_proc(Window&, UINT, WPARAM, LPARAM);
LRESULT owner_edit_proc(Window&, UINT, WPARAM, LPARAM);
LRESULT range_proc(Window&, UINT, WPARAM, LPARAM);
bool render_frame();
void draw_controls();
int edit_width(const Window& edit, std::string_view line, size_t bytes);
struct EditPreview {
    std::string line;
    int begin, end, caret, marked_end;
};
EditPreview edit_preview(const Window& edit);
void refresh_controls();
bool from_window(float x, float y, float* px, float* py);
void clear_gdi();
bool within(HWND owner, HWND hwnd);
void raise_window(HWND hwnd, HWND after);
std::string utf8(LPARAM wide);
int utf16(const std::string& text, LPARAM output, size_t capacity);

inline void changed(const Window& w)
{
    if (w.redraw) InvalidateRect(w.handle, nullptr, FALSE);
}

inline LRESULT notify(const Window& w, int code)
{
    return SendMessageA(w.parent, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(w.handle), code), LPARAM(w.handle));
}
} // namespace ra2::window
