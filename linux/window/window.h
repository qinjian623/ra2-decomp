// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <string_view>

struct SDL_Renderer;
struct SDL_Process;
struct SDL_Environment;

namespace ra2::window {
// The game can supply its font and CSF strings while a menu is active.
// Keep the window library usable before the engine loads those resources.
struct ControlFont {
    virtual std::string_view translate(const std::string& key) = 0;
    virtual int measure(std::string_view text) = 0;
    virtual bool draw(SDL_Renderer* renderer, std::string_view text, int x, int y, int width) = 0;
    // Preserve the original control if its own bitmap font covers the label.
    virtual bool uses_fallback(std::string_view) { return false; }
protected:
    ~ControlFont() = default;
};
ControlFont* set_control_font(ControlFont* font);
// One dialog uses this sheet. It contains two stacked ARGB8888 frames
// (normal and pressed). The window system copies the pixels immediately.
bool set_button_images(HWND dialog, const std::uint32_t* pixels, int width, int height);
void clear_button_images(HWND dialog = nullptr);
// Remove one visual line and any CR/LF from text, returning the line without the terminator.
std::string_view take_line(std::string_view& text, int width);
// Local trials use the original keyboard dialog with a temporary INI.
DLGPROC set_shortcut_dialog(DLGPROC handler);
// Generated trials play their local WAVs from the full sound options dialog.
DLGPROC set_sound_dialog(DLGPROC handler);
// Only offline trials use persistent Linux saves in the in-game options page.
DLGPROC set_mission_dialog(DLGPROC handler);
// Use a UTF-16 limit for text that enters engine message buffers.
void set_edit_units(HWND edit, unsigned units);
bool composing(HWND edit);
// True from the press dispatched to the game until release or focus loss.
bool game_key_held(unsigned vk);
#ifdef __APPLE__
void set_pointer_motion_handler(void (*handler)());
#endif
bool initialize();
unsigned presentations();
const char* driver();
void report_renderer();
// Start a game from the menu with its current window mode. The caller
// owns the returned process and can hide the menu after a successful start.
SDL_Process* start_with_display_mode(const char** command, bool (*configure)(SDL_Environment*) = nullptr);
bool repaint();
// Optional full-height RGB565 panel at the right edge, below controls. The
// caller owns the pixels until it clears the panel with set_panel(nullptr).
bool set_panel(const unsigned short* pixels, int width = 0, int height = 0);
// Paint the placement guide in game coordinates, below the panel and dialogs.
using Guide = void (*)(SDL_Renderer*, void*);
void set_guide(Guide draw, void* data = nullptr);
// Convert DirectDraw coordinates into the current SDL window's event units.
bool to_window(float x, float y, float* px, float* py);
// The installed game knows when the tactical view accepts player input.
using BattleInput = bool (*)();
void set_battle_input(BattleInput active);
void shutdown();
}
