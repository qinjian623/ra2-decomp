// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include "always.h"
#include "ini.h"
#include "xstraw.h"
#include "keyboard.h"
#include "winstub.h"
#include "ra2_ddraw.h"
#include "resources.h"
#include "window.h"
#include "map_view.h"
#include "voxel_view.h"
#include "image_view.h"
#include "landscape.h"
#include "terrain_view.h"
#include "production/production.h"
#include "units/battlefield.h"
#include <stdexcept>
#include "game_archive.h"
#include "file_picker.h"
#include "settings.h"
#include "../audio/library.h"
#include "../map/tiles/tiles.h"
#include "check.h"

extern bool WindowedMode;
extern KeyboardClass* Keyboard;

namespace {
bool check_ini()
{
    char text[] = "[General]\r\nWidth=800\r\nWindowed=yes\r\n";
    BufferStraw data(text, sizeof(text) - 1);
    INIClass ini;
    if (!ini.Load(data) || ini.Section_Count() != 1 ||
        ini.Get_Int("General", "Width", 0) != 800 || !ini.Get_Bool("General", "Windowed", false))
        return false;
    return ini.Put_CLSID("Test", "Stream", IID_IStream) &&
           ini.Get_CLSID("Test", "Stream", IID_IUnknown) == IID_IStream;
}

bool check_dialog()
{
    HWND dialog = CreateDialogParamA(ProgramInstance, MAKEINTRESOURCEA(226), MainWindow, nullptr, 0);
    if (!dialog) return false;
    HWND button = GetDlgItem(dialog, 1006);
    char text[64]{};
    auto len = SendMessageA(button, WM_GETTEXT, sizeof(text), LPARAM(text));
    bool ok = button && GetParent(button) == dialog && len && !std::strcmp(text, "GUI:ExitGame");
    DestroyWindow(dialog);
    SetFocus(MainWindow);
    return ok;
}

bool check_key()
{
    SDL_Event down{};
    down.type = SDL_EVENT_KEY_DOWN;
    down.key.key = SDLK_ESCAPE;
    down.key.scancode = SDL_SCANCODE_ESCAPE;
    down.key.down = true;
    if (!SDL_PushEvent(&down)) return false;
    const DWORD start = GetTickCount();
    while (GetTickCount() - start < 2000) {
        if (Keyboard->Check() && (Keyboard->Get() & 255) == VK_ESCAPE) return true;
        Sleep(1);
    }
    return false;
}
} // namespace

int play_movie(const char* name, bool test);

static void mount_field(ra2::game::Packages& packages, const char* theater = "TEMPERATE")
{
    packages.mount_core();
    for (const auto& name : ra2::tiles::theater_archives(theater))
        packages.optional(name.c_str());
}

static void load_field(ra2::game::Packages& packages, ra2::simulation::encounter::Battlefield& field,
                       const char* name, int starts, bool self_test)
{
    if (name) {
        field.map = ra2::game::load_landscape(name);
        if (field.map.starts.size() < unsigned(starts))
            throw std::runtime_error(starts == 1 ? "production needs a player start point" :
                                     "a battle needs at least two player start points");
        const char* theater = field.map.theater.c_str();
        field.custom = ra2::game::map_terrain(field.map, name);
        mount_field(packages, theater);
        auto ground = field.custom;
        if (!ground) ground = std::make_shared<ra2::tiles::TerrainCatalog>(theater);
        field.terrain.reserve(field.map.tiles.size());
        for (const auto& tile : field.map.tiles) {
            auto info = ground->lookup(tile.tile, tile.subtile);
            if (info) ++field.known;
            field.terrain.push_back(info);
        }
        std::printf("ra2: %s, %s, %d of %zu cells with TMP terrain data\n",
                    name, theater, field.known, field.map.tiles.size());
        if (field.known < int(field.map.tiles.size()))
            std::puts("ra2: missing tile definitions, using test ground for those cells");
    } else if (!self_test) mount_field(packages);
}

int production_view(bool self_test, bool opponent, bool from_menu, const char* name)
try {
    ra2::game::Packages packages;
    ra2::simulation::encounter::Battlefield field;
    load_field(packages, field, name, opponent ? 2 : 1, self_test);
    ra2::audio::Library audio(packages, !self_test);
    if (!self_test && !from_menu) ra2::game::load_settings(true);
    if (opponent) return ra2::simulation::production::skirmish(self_test, name ? &field : nullptr);
    return ra2::simulation::production::view(self_test, name ? &field : nullptr);
} catch (const std::exception& e) {
    std::fprintf(stderr, "ra2: %s: %s\n", name ? name : "production", e.what());
    return 1;
}

int battle_view(bool self_test, int stop_key, const NetworkMatch* match, const char* name)
try {
    ra2::simulation::encounter::Battlefield field;
    ra2::game::Packages packages;
    load_field(packages, field, name, 2, self_test);
    ra2::audio::Library audio(packages, !self_test);
    if (stop_key < 0)
        stop_key = self_test ? 'S' : ra2::game::stop_key(ra2::game::load_settings(true));
    return ra2::simulation::encounter::view(self_test, stop_key, match, name ? &field : nullptr);
} catch (const std::exception& e) {
    std::fprintf(stderr, "ra2: %s: %s\n", name ? name : "battle", e.what());
    return 1;
}

int engine_check(View view, const char* file, bool self_test, const NetworkMatch* match, const char* palette,
                 bool* selected_installation)
{
    auto fail = [](const char* what) {
        std::fprintf(stderr, "ra2: %s failed\n", what);
        return 1;
    };
    if (!check_ini()) return fail("INIClass");
    if (!ra2::window::initialize()) return fail("SDL video");
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    WindowedMode = GameInFocus = true;
    const bool terrain = view == View::terrain || view == View::encounter ||
                         view == View::voxel || view == View::image || view == View::production || view == View::skirmish;
    Create_Main_Window(ProgramInstance, SW_SHOWNORMAL,
                       terrain ? terrain_width : 800, terrain ? terrain_height : 600);
    struct Cleanup {
        ~Cleanup() {
            if (MainWindow) DestroyWindow(MainWindow);
            Keyboard = nullptr;
        }
    } cleanup;
    if (!MainWindow) return fail("Create_Main_Window");
    if (!check_dialog()) return fail("game dialog 226");
    if (selected_installation) {
        using ra2::game::SetupResult;
        const auto result = ra2::game::pick_installation();
        if (result == SetupResult::error) return fail("installation folder picker");
        if (result != SetupResult::back) {
            *selected_installation = result == SetupResult::start;
            return 0;
        }
    }
    if (view == View::menu) return menu_view(self_test);
    if (view == View::production || view == View::skirmish)
        return production_view(self_test, view == View::skirmish, false, file);
    if (view == View::encounter) return battle_view(self_test, -1, match, file);
    if (view == View::voxel) return ra2::game::voxel_view(file, self_test);
    if (view == View::image) return ra2::game::image_view(file, self_test, palette);
    if (terrain) return file ? ra2::game::landscape_view(file, self_test) : terrain_view(self_test);
    if (view == View::movie) {
        // Both BinkHandle and VQMovieHandle read Options.VoiceVolume.
        // The CLI viewer does not go through the menu's profile setup.
        if (!self_test) ra2::game::load_movie_volume();
        return play_movie(file, self_test);
    }
    const int draw = view == View::map ? ra2_native_map(file) : ra2_test_dsurface();
    if (view == View::map && draw) return 1;
    if (draw || !ra2::window::presentations()) {
        std::fprintf(stderr, "ra2: DSurface check %d: %s\n", draw, SDL_GetError());
        return 1;
    }
    std::printf("ra2: INIClass, dialog 226, DSurface RGB565 800x600, SDL %s\n", ra2::window::driver());
    if (self_test) {
        if (!check_key()) return fail("SDL to KeyboardClass");
        std::puts("ra2: KeyboardClass received Escape");
    } else {
        while (MainWindow) {
            if (Keyboard->Check() && (Keyboard->Get() & 255) == VK_ESCAPE) break;
            Sleep(10);
        }
    }
    return 0;
}
