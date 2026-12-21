// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pixels.h"
#include "shortcuts.h"
#include <array>
#include <vector>

namespace ra2::game {
// Use the legends on compact keyboards for long key names. Keep all of the
// modifier names, including the + signs, when wrapping a combination.
inline std::string panel_key(const Bindings& keys, const char* command)
{
    auto key = Shortcuts::key_name(keys, command);
    auto keypad = key.find("Keypad ");
    if (keypad != std::string::npos) key.replace(keypad, 7, "KP ");
    constexpr struct { const char* name; const char* label; } legends[] = {
        {"PageDown", "PgDn"}, {"PageUp", "PgUp"}, {"PrintScreen", "PrtSc"},
        {"ScrollLock", "ScrLk"}, {"CapsLock", "Caps"}, {"Backspace", "Bksp"}
    };
    for (const auto& [name, label] : legends) {
        auto pos = key.find(name);
        if (pos != std::string::npos) {
            key.replace(pos, std::strlen(name), label);
            break;
        }
    }
    return key;
}

inline int hint_width(const std::string& hint)
{
    int width = i18n::measure(hint, 12);
    return width > 0 ? width : int(hint.size()) * 6 - 1;
}

inline std::vector<std::string> order_hints(const Bindings& keys, int room)
{
    auto stop = panel_key(keys, "StopObject");
    auto guard = panel_key(keys, "GuardObject");
    auto first = stop + " " + i18n::translate("Stop");
    auto last = guard + " " + i18n::translate("Guard");
    auto both = first + "   " + last;
    if (hint_width(both) <= room) return {both};
    std::vector<std::string> rows;
    if (hint_width(first) <= room) rows.push_back(first);
    else rows.insert(rows.end(), {stop, i18n::translate("Stop")});
    if (hint_width(last) <= room) rows.push_back(last);
    else rows.insert(rows.end(), {guard, i18n::translate("Guard")});
    return rows;
}
} // namespace ra2::game

namespace ra2::factory {
constexpr int tools_y = 475, tools_bottom = 505, repair_x = 7, sell_x = 86, shield_x = 111;

struct Tools {
    bool shields;
    int width() const { return shields ? 50 : 75; }
    int sell() const { return shields ? 59 : sell_x; }
    bool contains(int start, int x) const { return x >= start && x < start + width(); }

    struct Lines {
        std::array<std::string_view, 3> rows;
        int count = 0;
        Lines(std::string_view key, int width)
        {
            const size_t capacity = (width - 2) / 6;
            while (!key.empty() && count < 3) {
                auto len = std::min(capacity, key.size());
                if (key.size() > capacity && key[capacity] != '+') {
                    auto split = key.rfind('+', capacity - 1);
                    if (split != std::string_view::npos && split > 0) len = split + 1;
                }
                rows[count++] = key.substr(0, len);
                key.remove_prefix(len);
            }
        }
    };

    // The original two-button layout can fit Ctrl+Shift+K on one line.
    // With shields, use a second line and borrow 8 px above only for a third.
    int top;
    Tools(bool enabled, std::string_view repair, std::string_view sell_key)
        : shields(enabled), top(tools_y)
    {
        if (Lines(repair, width()).count > 2 || Lines(sell_key, width()).count > 2) top -= 8;
    }

    void draw(pixels::Canvas c, int x, const char* name, std::string_view key, bool active) const
    {
        using namespace pixels;
        Lines lines(key, width());
        c.box(x, top, width(), tools_bottom - top, active ? rgb(0x254d5e) : rgb(0x142933));
        c.box(x, top, 2, tools_bottom - top, active ? amber : border);
        c.label(x + 7, top + (lines.count > 1 ? 3 : 4), name, active ? amber : paper, 1);
        for (int i = 0; i < lines.count; ++i) {
            auto row = lines.rows[i];
            int left = std::min(7, width() - (6 * int(row.size()) - 1));
            int y = lines.count == 1 ? tools_y + 19 : tools_bottom - 8 * (lines.count - i);
            c.literal(x + left, y, row, cyan);
        }
    }
};
} // namespace ra2::factory
