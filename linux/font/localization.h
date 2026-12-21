// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <string_view>

struct SDL_Renderer;
namespace ra2::pixels { struct Canvas; }

namespace ra2::i18n {
// Targets which don't link the optional font keep the existing ASCII renderer.
#ifdef RA2_MENU_CHINESE
bool chinese();
const char* font_license();
std::string_view lookup(std::string_view source);
std::string status(std::string_view source);
bool draw_label(const pixels::Canvas&, int x, int y, const char* text, unsigned short color, int scale);
int measure(std::string_view text, int height = 14);
int measure_control(std::string_view text);
// Use the 14 px control glyphs for a filename, in either interface language.
bool draw_name(const pixels::Canvas&, int x, int y, int width, std::string_view text, unsigned short color);
bool draw(SDL_Renderer*, std::string_view text, int x, int y, int width);
#else
inline bool chinese() { return false; }
inline const char* font_license() { return ""; }
inline std::string_view lookup(std::string_view) { return {}; }
inline std::string status(std::string_view) { return {}; }
inline bool draw_label(const pixels::Canvas&, int, int, const char*, unsigned short, int) { return false; }
inline int measure(std::string_view, int = 14) { return -1; }
inline int measure_control(std::string_view) { return -1; }
inline bool draw_name(const pixels::Canvas&, int, int, int, std::string_view, unsigned short) { return false; }
inline bool draw(SDL_Renderer*, std::string_view, int, int, int) { return false; }
#endif

// All dictionary values are null-terminated and live for the whole process.
inline const char* translate(const char* source)
{
    if (!source) return "";
    const auto value = lookup(source);
    return value.empty() ? source : value.data();
}
} // namespace ra2::i18n
