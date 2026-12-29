// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include "../../linux/ai/skirmish/battle.h"
#include "../../linux/ddraw/display_modes.h"
#include "components.h"
#include "engine_session.h"
#include "game_directory.h"
#include "find_game.h"
#include "steam_folders.h"
#include "installed_game.h"
#include "metal.h"
#include "metal_batch.h"
#include "metal_profile.h"
#include "special.hh"
#include "window.h"

#if !defined(__APPLE__) || !defined(__aarch64__)
#error "This game target runs on Apple silicon."
#endif

namespace fs = std::filesystem;
int test_skirmish(int players);
void test_pointer_motion();
void test_skirmish_size(int width, int height);
extern bool GameInFocus;
extern bool TacticalActive;
extern SpecialDialogType SpecialDialog;
void __cdecl Process_Mouse_Unthreaded();

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IOLBF, 0);
    if (argc == 2 && std::string_view(argv[1]) == "--find-game") {
        const auto paths = ra2::game::steam_folders();
        for (const auto& path : paths) std::puts(path.c_str());
        return paths.empty() ? 1 : 0;
    }
    SDL_SetAppMetadata("RA2", "1.001", "org.ra2-decomp.native");
    // The SDK starts a private, offscreen match and supplies its installation
    // explicitly. It must never present the game picker or open the main menu.
    if (argc >= 4 && std::string_view(argv[1]) == "--game-dir" && std::string_view(argv[3]) == "--bot-skirmish") {
        SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
        return ra2::bot::run(argv[2], argc - 4, argv + 4);
    }
    enum class Mode { menu, verify, startup, campaign, resume };
    Mode mode = Mode::menu;
    fs::path game;
    bool choose = false;
    const char* mission = nullptr;
    const char* test_slot = nullptr;
    bool self_test = false;
    int players = 0;
    bool motion_test = false, timed_cursor = false;
    bool test_size = false, frame_limit = false;
    auto& campaign_test = ra2::game::campaign_test;
    bool show_stats = false, cpu = false, verify = false;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "--game-dir" && i + 1 < argc) {
            game = argv[++i];
            if (game.empty()) return 64;
        }
        else if (arg == "--choose-game") choose = true;
        else if (arg == "--test-resolution" && i + 1 < argc) {
            const std::string_view size(argv[++i]);
            if (test_size) return 64;
            for (const auto& dims : ra2::ddraw::modes) {
                if (dims[0] >= 800 && size == std::to_string(dims[0]) + "x" + std::to_string(dims[1])) {
                    test_size = true;
                    campaign_test.width = dims[0];
                    campaign_test.height = dims[1];
                    break;
                }
            }
            if (!test_size) return 64;
        }
        else if (arg == "--test-frames" && i + 1 < argc) {
            const std::string_view n(argv[++i]);
            const auto end = n.data() + n.size();
            auto result = std::from_chars(n.data(), end, campaign_test.frames);
            if (frame_limit || result.ec != std::errc{} || result.ptr != end || !campaign_test.frames)
                return 64;
            frame_limit = true;
        }
        else if (arg == "--test-pointer" || arg == "--test-timed-pointer") {
            motion_test = true;
            timed_cursor = arg == "--test-timed-pointer";
        }
        else if (arg == "--cpu-render") cpu = true;
        else if (arg == "--trace-metal") { ra2::gpu::trace_waits(); show_stats = true; }
        else if (arg == "--metal-stats") show_stats = true;
        else if (arg == "--verify-metal") verify = true;
        else if (arg == "--original-menu" || arg == "--menu") mode = Mode::menu;
        else if (arg == "--test-skirmish" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            if (value != "2" && value != "8") return 64;
            players = value == "2" ? 2 : 8;
            self_test = true;
        }
        else if (arg == "--test-save-in" && i + 1 < argc) {
            test_slot = argv[++i];
            self_test = true;
        }
        else if (arg == "--check-install") mode = Mode::verify;
        else if (arg == "--check-startup") mode = Mode::startup;
        else if (arg == "--self-test" || arg == "--check-original") self_test = true;
        else if ((arg == "--play-campaign" || arg == "--resume-campaign") && i + 1 < argc) {
            mode = arg == "--play-campaign" ? Mode::campaign : Mode::resume;
            mission = argv[++i];
        } else if (arg == "--version") {
            std::puts("RA2 macOS arm64 / Metal, engine 1.001");
            return 0;
        } else {
            std::fprintf(stderr, "RA2 --find-game\n"
                         "RA2 --game-dir DIR --bot-skirmish [--list-maps | --list-countries | --map NAME --seed N --swap --follow TYPE]\n"
                         "RA2 [--game-dir DIR | --choose-game] [--check-install | --check-startup | --original-menu | "
                         "--play-campaign ID | --resume-campaign ID] [--self-test] [--test-save-in DIR] "
                         "[--test-frames N] [--test-resolution WIDTHxHEIGHT] "
                         "[--test-skirmish 2|8 [--test-pointer | --test-timed-pointer]] "
                         "[--cpu-render | --verify-metal] [--metal-stats | --trace-metal]\n");
            return arg == "--help" ? 0 : 64;
        }
    }
    const bool testing_campaign = self_test && (mode == Mode::campaign || mode == Mode::resume);
    if (choose && (!game.empty() || mode != Mode::menu || self_test)) return 64;
    if (((test_slot || frame_limit) && !testing_campaign) || (players && mode != Mode::menu)) return 64;
    if ((cpu && verify) || (motion_test && !players)) return 64;
    if (test_size && !players && !testing_campaign) return 64;
    if (test_size && players) test_skirmish_size(campaign_test.width, campaign_test.height);
    if (motion_test) test_pointer_motion();
    if (!timed_cursor) ra2::window::set_pointer_motion_handler([] {
        // The pause menu keeps TacticalActive set while the simulation and
        // its cursor updates are suspended.
        if (GameInFocus && (!TacticalActive || SpecialDialog != SDLG_NONE))
            Process_Mouse_Unthreaded();
    });
    ra2::gpu::set_enabled(!cpu);
    ra2::gpu::set_verify(verify);
    if (self_test || mode == Mode::verify) {
        SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        ra2::metal::hide_test_window();
    }
    if (game.empty()) {
        const char* root = SDL_GetBasePath();
        if (!root) return 1;
        const auto picker = !self_test && mode == Mode::menu ? ra2::mac::choose_game : nullptr;
        auto selected = ra2::mac::find_game(root, picker, choose);
        if (selected == ra2::mac::Selection::cancelled) return 0;
        if (selected != ra2::mac::Selection::ready) {
            std::fputs("RA2: no complete Steam 1.001 installation found. Use --game-dir DIR.\n", stderr);
            return 1;
        }
    } else if (!ra2::platform::set_game_directory(game.c_str())) {
        std::perror(game.c_str());
        return 1;
    }
    ra2::EngineComponents components;
    if (!components) {
        std::fputs("RA2: cannot initialize MIX archives\n", stderr);
        return 1;
    }
    int result;
    switch (mode) {
    case Mode::verify: result = ra2::game::check_install(); break;
    case Mode::startup: result = ra2::game::check_startup(); break;
    case Mode::campaign:
    case Mode::resume: result = ra2::game::play_campaign(mission, mode == Mode::resume, self_test, test_slot); break;
    default: result = ra2::game::play_installed_menu(self_test, players ? test_skirmish : nullptr, players); break;
    }
    if (show_stats || verify) ra2::gpu::report();
    if (verify) {
        auto counters = ra2::gpu::stats();
        if (counters.errors || counters.cpu_frames || !counters.direct_frames ||
            counters.checked_frames != counters.direct_frames) return 1;
        for (unsigned i = 0; i < unsigned(ra2::gpu::Family::count); ++i)
            if (counters.mismatches[i] || counters.fallbacks[i]) return 1;
    }
    return result;
}
