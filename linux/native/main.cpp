// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <charconv>
#include <cstring>
#include <string>
#include <vector>
#include "always.h"
#include "winstub.h"
#include "version.h"
#include "globals.h"
#include "trial.h"
#include "engine_session.h"
#include "installed_game.h"
#include "../ai/skirmish/battle.h"
#include "game_directory.h"
#include "launch_folder.h"
#include "steam_folders.h"
#include "settings.h"
#include "window.h"
#include "check.h"
#include "components.h"
#include "landscape.h"
#include "catalog.h"
#include "unit_art_catalog.h"
#include "../net/duel.h"
#include "../font/localization.h"
#include "../storage/check_save.h"

int CALLBACK WinMain(HINSTANCE, HINSTANCE, char*, int);
int check_game_data();

static int usage(FILE* out)
{
    std::fprintf(out,
        "Usage: ra2 [--game-dir DIR] [--menu | -- GAME_ARGS...]\n"
        "       ra2 [--game-dir DIR] --original-menu [--self-test]\n"
        "       ra2 --game-dir DIR --bot-skirmish [--list-maps | --list-countries | --map NAME --seed N --swap --follow TYPE]\n"
        "       ra2 --find-game\n"
        "       ra2 [--game-dir DIR] [--self-test] (--play-campaign ID | --resume-campaign ID)\n"
        "       ra2 [--game-dir DIR] --mission-test (--scenario [FILE] | --export-scenario FILE [--battlefield MAP [--starts N]])\n"
        "       ra2 --mission-test --example {training,outpost,sentry,harbour,escort,relief}\n"
        "       ra2 [--game-dir DIR] --mission-test --export-campaign DIR\n"
        "       ra2 [--game-dir DIR] --mission-test --export-map FILE [--seed-file SETTINGS.sed | --players 2..8 ...] [--save-seed FILE.sed]\n"
        "                [--seed 0..65535] [--lake | --islands] [--map-size small|medium|large|huge] [--ore-density 0..100]\n"
        "       ra2 [--game-dir DIR] --mission-test (--list-saves | --load-save ID)\n"
        "       ra2 [--game-dir DIR] --mission-test (--list-network-saves | --load-network-save ID [--port N | --serial COM1])\n"
        "       ra2 [--game-dir DIR] --mission-test [--resume | --self-test] [--engine-skirmish | --skirmish | --production | --flight | --naval | --base-battle [--air-support] [--naval-support] [--strait] [--redeploy] [--build-off-ally] [--destroy-all] [--crates] [--starting-units N] | --campaign [FILE] | --sample-campaign] [--shields] [--defenses] [--engineers] [--engine-sidebar] [--host | --join [--use-host-rules]]\n"
        "                [--resolution WxH] [--players 2..8] [--computers N] [--teams T ...] [--seat N] [--player-name NAME] [--port N | --serial COM1..4] [--battlefield FILE [--starts N ...] [--tech-sites]] [--side red|blue] [--language zh|en]\n"
        "                [--record-file FILE | --replay-file FILE]\n"
        "                [--shroud | --fog] [--difficulty easy|normal|hard] [--ai-levels LEVEL ...] [--credits N]\n"
        "       ra2 [--game-dir DIR] (--list-content | --list-resources | --list-unit-art | --recommend-unit-art | --check-data | --check-install | --check-startup | --check-map FILE | --check-save FILE)\n"
        "       ra2 [--game-dir DIR] [--self-test] [--menu | --terrain [FILE] | --encounter [FILE] | --production [FILE] | --skirmish [FILE]]\n"
        "       ra2 [--game-dir DIR] [--self-test] [--map PATH | --movie FILE | --voxel FILE]\n"
        "       ra2 [--game-dir DIR] [--self-test] --image FILE [--palette PAL]\n"
        "       ra2 [--game-dir DIR] [--self-test] (--host | --join) [ROOM] [--port N] [--battlefield FILE]\n"
        "       ra2 --display-test | --font-license\n"
        "Add --language zh or --language en to choose a Linux interface language.\n"
        "With no arguments, look for Steam 1.001 in your saved folder, GameData and Steam libraries.\n"
        "If needed, choose the installation folder or go back to the Linux tools.\n"
        "Use -- alone to test WinMain (requires the Windows launcher).\n"
        "--list-content   List maps, movies, images, voxel models, saved games and replays.\n"
        "--list-unit-art  Check local unit graphics and show matching [UnitArt] settings.\n"
        "--recommend-unit-art  Print a suggested [UnitArt] profile. Redirect to a new .ini file.\n"
        "--find-game      List registered Steam game directories without changing settings.\n"
        "--list-resources List selected local data, images and media packs, including the containing MIX.\n"
        "--play-campaign ID    Play a local campaign by BATTLEMD.INI ID, e.g. ALL1 or SOV1. F6 saves, F10 loads, F12 exits.\n"
        "--resume-campaign ID  Resume the selected campaign's F6 save.\n"
        "--check-data     Check selected startup MIX, CSF and INI files.\n"
        "--check-install  Load local game resources and report campaigns without starting a match.\n"
        "--check-startup  Check the game disc and run Init_Game in a window, then exit.\n"
        "--check-map FILE   Read the map, terrain and player starts without opening a window.\n"
        "--check-save FILE  Inspect metadata and the compressed game stream.\n"
        "--version        Print the engine and embedded product versions.\n"
        "--menu           Use the game's original menus with an installed expansion.\n"
        "--original-menu  Open the original game interface from the selected directory.\n"
        "                 Add --self-test to click Quit and confirm with a temporary profile and no audio.\n"
        "--tools          Open Linux tools and the standalone trials.\n"
        "--mission-test   Play with generated data and the original game loop. Add --help for trial options.\n"
        "                 --art-config FILE selects an INI for local sprites, icons and models for this run.\n"
        "                 --scenario reads a mission with the trial object types. Omit FILE to play the example.\n"
        "                 --export-scenario FILE writes the editable example. Existing files are kept.\n"
        "                 Add --battlefield MAP to --export-scenario to reference a map in the same directory.\n"
        "                 --export-map FILE writes a new map for 2..8 players. Use --lake for a lake or --islands\n"
        "                 for separate islands. Enable --air-support or --naval-support.\n"
        "                 --save-seed saves the resulting settings. --seed-file restores them.\n"
        "                 F1 opens the briefing for scenarios, campaigns and engine sidebar trials.\n"
        "                 In naval base battles without shroud, F4 shows a suitable coast if one is available.\n"
        "                 Hold Q and click to plot a route. Release Q to start. X scatters, Ctrl+F follows a unit.\n"
        "                 F11 saves a PCX screenshot under the user's ra2-decomp/screenshots directory.\n"
        "                 --difficulty easy|normal|hard sets the mission, campaign or base opponent difficulty.\n"
        "                 --ai-levels sets each computer in order. Use default, easy, normal or hard.\n"
        "                 --teams accepts one value per seat, 0 for independent or 1 through 4 for a team.\n"
        "                 Offline: F5/F9 for quick saves, F6/F10 for disk, F7/F8 for named saves.\n"
        "                 --resume loads the F6 save. --campaign plays two training missions or a .campaign file.\n"
        "                 LAN: the host presses F6 while all players are present. Each player keeps their save\n"
        "                 and adds --resume to their original command with the same seat, map and settings.\n"
        "                 Use --record-file for a new trial, campaign, LAN or cable match.\n"
        "                 Watch with --replay-file offline. Omit all connection options.\n"
        "                 Flight and naval trials: 8 builds an airfield or shipyard, 9 orders an aircraft or patrol boat.\n"
        "                 0 builds a hovercraft. Select infantry or a vehicle and click the craft to board.\n"
        "                 On land, click the selected craft again or press Ctrl+D to unload.\n"
        "                 Ctrl+D also evacuates a selected garrison. D deploys the base vehicle in base battles.\n"
        "                 --river plays Alder Crossing, a two-player base field with a repairable bridge.\n"
        "                 Add --host or --join --use-host-rules --seat 2 to play over UDP. Both sides use --river.\n"
        "                 --strait puts two bases on opposite shores of the built-in field and enables ships.\n"
        "                 Play against one computer that can land troops, or a second player over UDP or a serial cable.\n"
        "                 --naval-support adds ships to base battles and a lake to the built-in field. Use the sidebar\n"
        "                 to order ships when aircraft or engineers occupy the 8, 9 or 0 shortcuts.\n"
        "                 --engineers enables repairs and capture in production and base battles. Train with 8 or 0 with aircraft.\n"
        "                 --tech-sites imports neutral facilities from an external --battlefield for --base-battle with --engineers.\n"
        "                 --engine-skirmish opens the original setup dialog with generated units.\n"
        "                 Use --battlefield FILE for a local map or an entry in a map pack.\n"
        "                 --players 2 to 8 limits the available starts in this dialog (default 8).\n"
        "                 --players counts everyone in a base battle, including 1 to 7 computer players offline.\n"
        "                 --players 4 --computers 2 reserves LAN seats 3 and 4 for the computer.\n"
        "                 --join --use-host-rules gets a base battle's rules. Choose the same map and your own seat.\n"
        "                 --player-name NAME labels live chat and results (up to 19 UTF-8 bytes).\n"
        "                 --serial COM1 uses a direct cable for two players. Set RA2_COM1 to the Linux serial device.\n"
        "                 Press F2 to switch between results and the battlefield after a match.\n"
        "                 --teams 1 2 1 2 pairs seats 1 and 3 against 2 and 4. Use 0 for an independent player.\n"
        "                 --engine-sidebar uses original tabs in production, base battles and LAN base battles.\n"
        "                 --defenses enables sentries. Build a power plant and use the defense tab or the last panel row.\n"
        "                 --shields adds building shields in production or base battles. Build power, then F and click.\n"
        "                 --starting-units N gives each base 0 to 10 starting scouts and infantry (default 0).\n"
        "                 --build-off-ally allows construction beside allied yards.\n"
        "                 --crates places random bonuses on land and water.\n"
        "                 --redeploy lets a yard move again. --destroy-all requires eliminating units too.\n"
        "                 Base battles support --air-support. Offline: --side blue swaps player colours.\n"
        "                 Base battles: --shroud hides unexplored areas. --fog also dims areas out of sight.\n"
        "                 Initial credits: 5000, 10000 (default), 15000, 20000, 30000 or 50000. The computer gets double.\n"
        "--encounter [FILE]  Vehicle and infantry test on the built-in field or map start points.\n"
        "                 Click to move. A attacks. Arrows pan. Tab switches the camera.\n"
        "--production [FILE]  Build a base and train units. Keys 1-6 order, click to place.\n"
        "--skirmish [FILE]    Build and defend a base against the computer.\n"
        "                 Production and skirmish: F5/F9 quick save/load, F6/F10 save/resume on disk.\n"
        "--host, --join   Two-player combat. Host has the vehicle, guest has the infantry.\n"
        "                 Room names use 1 to 19 UTF-8 bytes and are case sensitive.\n"
        "                 Defaults to local peers only, room Duel, UDP port 35000.\n"
        "--battlefield FILE   Use a map with a distinct start for each player.\n"
        "                     ZIP examples: Fields.zip:River.yrm or Fields.zip:Valley.yro:South.map.\n"
        "--terrain        Test map reachability. Left: ridge, middle: start, right: goal.\n"
        "                 Enter: walk/stop, Space: toggle pass, R: reset, Escape: exit.\n"
        "--terrain FILE   Inspect levels, overlays and player starts. +/- zoom, arrows pan.\n"
        "--movie FILE     Play a BIK or VQA file from disk or the game archives.\n"
        "--voxel FILE     Inspect a VXL model and companion HVA on disk or in game archives.\n"
        "--image FILE     View an SHP sprite, theater sprite or PCX screenshot. Set SHP colors with --palette.\n"
        "--map PATH       Display the embedded preview from a map or MIX:map.\n"
        "--self-test      Exercise the selected view or test graphics and input, then exit.\n"
        "--display-test   Keep the graphics test open until Escape or close.\n");
    return out == stdout ? 0 : 64;
}

int main(int argc, char** argv)
{
    if (argc >= 4 && !std::strcmp(argv[1], "--game-dir") && !std::strcmp(argv[3], "--bot-skirmish"))
        return ra2::bot::run(argv[2], argc - 4, argv + 4);
    if (argc == 2 && !std::strcmp(argv[1], "--find-game")) {
        const auto dirs = ra2::game::steam_folders();
        for (const auto& dir : dirs) std::puts(dir.c_str());
        return dirs.empty() ? 1 : 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--version")) {
        ProgramInstance = GetModuleHandleA(nullptr);
        std::printf("ra2 Linux x86, engine %s, product %s\n", VerNum.Version_Name(), Version_Name());
        return 0;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--font-license")) {
        const char* license = ra2::i18n::font_license();
        std::puts(*license ? license : "This build has no embedded Chinese font.");
        return 0;
    }
    const char* dir = nullptr;
    const char* file = nullptr;
    const char* language = nullptr;
    const char* battlefield = nullptr;
    const char* palette = nullptr;
    View view = View::none;
    enum class Action { game, data, install, campaign, resume, startup, list, resources, unit_art, recommend, save, map_info, viewer };
    Action action = Action::game;
    bool tools = false, force_menu = false;
    bool self_test = false, network = false, has_port = false, original = false;
    NetworkMatch match;
    std::string command;
    for (int i = 1; i < argc; ++i) {
        auto is = [&](const char* option) { return !std::strcmp(argv[i], option); };
        if (is("--help") || is("-h")) return usage(stdout);
        if (is("--game-dir") && i + 1 < argc) { dir = argv[++i]; continue; }
        if (is("--language") && i + 1 < argc && !language) {
            language = argv[++i];
            if (std::strcmp(language, "zh") && std::strcmp(language, "en")) return usage(stderr);
            continue;
        }
        if (is("--palette") && !palette && i + 1 < argc) {
            palette = argv[++i];
            if (!*palette || palette[0] == '-') return usage(stderr);
            continue;
        }
        if (is("--self-test")) { self_test = true; continue; }
        if (is("--battlefield") && !battlefield && i + 1 < argc) {
            battlefield = argv[++i];
            if (!*battlefield || battlefield[0] == '-') return usage(stderr);
            continue;
        }
        if (is("--port") && !has_port && i + 1 < argc) {
            const char* value = argv[++i];
            const char* end = value + std::strlen(value);
            auto parsed = std::from_chars(value, end, match.port);
            if (parsed.ec != std::errc() || parsed.ptr != end || match.port < 1024 || match.port > 65535)
                return usage(stderr);
            has_port = true;
            continue;
        }
        if (action != Action::game) return usage(stderr);
        if (is("--mission-test")) {
            std::vector<const char*> args(argv + 1, argv + i);
            args.insert(args.end(), argv + i + 1, argv + argc);
            return ra2::game::launch_trial(int(args.size()), args.data(), false);
        }
        if (is("--") && !self_test) {
            original = true;
            while (++i < argc) {
                if (!command.empty()) command += ' ';
                command += argv[i];
            }
            break;
        }
        action = Action::viewer;
        if (is("--check-data")) action = Action::data;
        else if (is("--check-install")) action = Action::install;
        else if ((is("--play-campaign") || is("--resume-campaign")) && i + 1 < argc) {
            action = is("--play-campaign") ? Action::campaign : Action::resume;
            file = argv[++i];
            if (!*file || *file == '-') return usage(stderr);
        }
        else if (is("--check-startup")) action = Action::startup;
        else if (is("--display-test")) view = View::display;
        else if (is("--list-content")) action = Action::list;
        else if (is("--list-resources")) action = Action::resources;
        else if (is("--list-unit-art")) action = Action::unit_art;
        else if (is("--recommend-unit-art")) action = Action::recommend;
        else if (is("--menu") || is("--tools") || is("--original-menu")) {
            view = View::menu;
            tools = is("--tools");
            force_menu = is("--original-menu");
        }
        else if (is("--host") || is("--join")) {
            view = View::encounter;
            network = true;
            match.guest = is("--join");
            if (i + 1 < argc && argv[i + 1][0] != '-') match.room = argv[++i];
            if (!ra2::net::valid_room(match.room)) return usage(stderr);
        }
        else if (is("--terrain") || is("--encounter") || is("--production") || is("--skirmish")) {
            view = is("--terrain") ? View::terrain : is("--encounter") ? View::encounter :
                   is("--production") ? View::production : View::skirmish;
            if (i + 1 < argc && argv[i+1][0] != '-') {
                file = argv[++i];
                if (!*file) return usage(stderr);
            }
        }
        else if (is("--image") && i + 1 < argc) {
            view = View::image;
            file = argv[++i];
            if (!*file || file[0] == '-') return usage(stderr);
        }
        else if ((is("--movie") || is("--voxel") || is("--map") || is("--check-save") || is("--check-map")) && i + 1 < argc) {
            if (is("--check-save")) action = Action::save;
            else if (is("--check-map")) action = Action::map_info;
            else view = is("--movie") ? View::movie : is("--voxel") ? View::voxel : View::map;
            file = argv[++i];
            if (!*file) return usage(stderr);
        } else return usage(stderr);
    }
    if (palette && view != View::image) return usage(stderr);
    if ((has_port || battlefield) && !network) return usage(stderr);
    if (network) file = battlefield;
    if (self_test && (view == View::display || (action != Action::game && action != Action::viewer &&
        action != Action::campaign && action != Action::resume)))
        return usage(stderr);
    if (language) {
        if (setenv("RA2_LANGUAGE", language, 1)) {
            std::perror("RA2_LANGUAGE");
            return 1;
        }
        if (!std::strcmp(language, "zh") && !ra2::i18n::chinese())
            std::fputs("ra2: built without the Chinese font, using English labels\n", stderr);
    }
    if (!ra2::platform::set_game_directory(dir ? dir : ".")) {
        std::perror(dir ? dir : ".");
        return 1;
    }
    const auto startup = ra2::files::game_root();
    if (!self_test && !original && (action == Action::game || view == View::menu))
        ra2::game::init_menu_directory(!dir);
    ra2::EngineComponents components;
    if (!components) {
        std::fputs("ra2: failed to register the native MIX component\n", stderr);
        return 1;
    }
    if (action == Action::campaign || action == Action::resume)
        return ra2::game::play_campaign(file,action == Action::resume,self_test);
    if (action == Action::install) return ra2::game::check_install();
    if (action == Action::startup) return ra2::game::check_startup();
    if (action == Action::list) return ra2::game::list_content();
    if (action == Action::resources) return ra2::game::list_resources();
    if (action == Action::unit_art || action == Action::recommend)
        return ra2::game::list_unit_art(action == Action::recommend);
    if (action == Action::data) return check_game_data();
    if (action == Action::map_info) return ra2::game::check_map(file);
    if (action == Action::save) return check_save(file);
    if (view == View::none && !self_test && !original) view = View::menu;
    bool prompt = false, selected = false;
    if (!original && view == View::menu && !tools) {
        if (force_menu || (!self_test && dir && ra2::game::installed_menu_available()))
            return ra2::game::play_installed_menu(self_test);
        if (!self_test && !dir) {
            using ra2::game::InstallResult;
            const auto found = ra2::game::find_installation(startup);
            if (found == InstallResult::error) return 1;
            if (found == InstallResult::selected) return ra2::game::play_installed_menu(false);
            prompt = true;
        }
    }
    const int result = original ? WinMain(GetModuleHandleA(nullptr), nullptr, command.data(), SW_SHOWNORMAL)
                                : engine_check(view, file, self_test, network ? &match : nullptr, palette,
                                               prompt ? &selected : nullptr);
    // The picker has released its window and keyboard. Keep the registered
    // dialog classes alive for the original menu, which owns SDL shutdown.
    if (selected) return ra2::game::play_installed_menu(false);
    ra2::window::shutdown();
    return result;
}
