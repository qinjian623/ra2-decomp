// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial.h"
#include "settings.h"
#include "mission_examples.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <sstream>
#include <string_view>
#include "../font/localization.h"
#include "always.h"
#include "win.h"
#include "window.h"
#include "msgloop.h"

namespace ra2::game {
namespace {
std::vector<const char*> runner()
{
    // The launcher knows the current location of the relocated i386 libraries.
    // When run directly, use the interpreter and binary from this CMake build.
    if (const char* script = std::getenv("RA2_TRIAL_RUNNER"); script && *script)
        return {script, "--mission-test"};
    return {"python3", RA2_TRIAL_SCRIPT, "--interactive", RA2_TRIAL_BINARY};
}

const char* game_name(const std::string& kind)
{
    if (kind == "solo") return "Scout trial";
    if (kind == "skirmish") return "Skirmish";
    if (kind == "production") return "Factory trial";
    if (kind == "flight") return "Flight trial";
    if (kind == "naval") return "Naval trial";
    if (kind == "base") return "Base battle";
    if (kind == "airbase") return "Air battle";
    if (kind == "campaign") return "Training campaign";
    if (kind == "scenario") return "Custom mission";
    return nullptr;
}
std::istringstream save_rows(const char* option)
{
    auto command = runner();
    command.insert(command.end(), {option, nullptr});
    auto* child = SDL_CreateProcess(command.data(), true);
    if (!child) return std::istringstream();
    int code = -1;
    size_t size = 0;
    auto* data = static_cast<char*>(SDL_ReadProcess(child, &size, &code));
    std::istringstream input(data && !code ? std::string(data, size) : std::string());
    SDL_free(data);
    SDL_DestroyProcess(child);
    return input;
}
} // namespace

std::vector<NetworkSave> network_saves(std::istream& input, bool serial)
{
    std::vector<NetworkSave> saves;
    auto count = [](const std::string& s) {
        return s.size() == 1 && s[0] >= '0' && s[0] <= '8' ? s[0] - '0' : -1;
    };
    for (std::string row; std::getline(input, row);) {
        std::istringstream fields(row);
        std::string date, kind, seat, humans, cpus, frame, connection, map, id;
        if (!std::getline(fields, date, '\t') || !std::getline(fields, kind, '\t') ||
            !std::getline(fields, seat, '\t') || !std::getline(fields, humans, '\t') ||
            !std::getline(fields, cpus, '\t') || !std::getline(fields, frame, '\t') ||
            !std::getline(fields, connection, '\t') || !std::getline(fields, map, '\t') ||
            !std::getline(fields, id) || id.empty() || id.front() == '-' ||
            !std::all_of(id.begin(), id.end(), [](unsigned char c) { return c > 32 && c < 127; })) continue;
        if (connection != (serial ? "serial" : "udp") || date.size() != 16 || map.empty() ||
            (kind != "solo" && kind != "base" && kind != "airbase") ||
            count(humans) < 2 || count(seat) < 1 || count(seat) > count(humans) ||
            count(cpus) < 0 || count(humans) + count(cpus) > 8 ||
            ((serial || kind == "solo") && (humans != "2" || cpus != "0")) ||
            frame.empty() || frame.find_first_not_of("0123456789") != frame.npos) continue;
        const char* role = seat == "1" ? "Host" : "Seat";
        // Keep the full ID for loading. Put the marker first so that even
        // a long frame number cannot hide which copy is being selected.
        const bool previous = id.rfind("previous-", 0) == 0;
        // The 560-pixel list fits 68 characters with the fallback font.
        const char* gap = previous ? " " : frame.size() > 7 ? "  " : "    ";
        std::string text = previous ? std::string(i18n::translate("Previous")) + " " : "";
        text += date + gap + i18n::translate(game_name(kind)) + gap + i18n::translate(role) +
                " " + seat + "/" + humans + gap + i18n::translate("AI") + " " + cpus +
                gap + i18n::translate("Frame") + " " + frame;
        const bool river = map == "/river";
        if (river && (kind == "solo" || humans != "2" || cpus != "0")) continue;
        saves.push_back({id, text, river || map == "-" ? "" : map, river});
    }
    return saves;
}

std::vector<NetworkSave> network_saves(bool serial)
{
    auto input = save_rows("--list-network-saves");
    return network_saves(input, serial);
}

Entries trial_saves()
{
    auto input = save_rows("--list-saves");
    Entries files;
    // The helper lists local slots in reverse date order, with no tabs or
    // newlines in names. Only its save ID is sent back to the launcher.
    for (std::string row; std::getline(input, row);) {
        std::istringstream fields(row);
        std::string date, kind, name, map, id;
        if (!std::getline(fields, date, '\t') || !std::getline(fields, kind, '\t') ||
            !std::getline(fields, name, '\t') || !std::getline(fields, map, '\t') ||
            !std::getline(fields, id) || id.empty()) continue;
        const auto* label = game_name(kind);
        // A leading slash denotes a bundled example, never a filename.
        if ((kind == "base" || kind == "airbase") && map == "/river") {
            label = "Alder Crossing";
            map = "-";
        }
        if (kind == "scenario" && !map.empty() && map[0] == '/') {
            for (const auto& sample : examples)
                if (map.compare(1, map.npos, sample.id) == 0) label = sample.title;
            map = "-";
        }
        if (!label) continue;
        if (name == "/F6") name = i18n::translate("F6 / Disk save");
        std::string text = date + "    " + i18n::translate(label) + "    " + name;
        FileKind original = FileKind::none;
        if (map != "-") {
            text += "    " + map;
            original = kind == "campaign" ? FileKind::campaign :
                       kind == "scenario" ? FileKind::scenario : FileKind::field;
        }
        files.push_back({id, text, original});
    }
    return files;
}

static int run_child(std::vector<const char*>& command, bool from_menu, const char* what)
{
    command.push_back(nullptr);
    auto preferences = [](SDL_Environment* env) {
        const auto& changes = pending_menu_settings();
        return changes.empty() || SDL_SetEnvironmentVariable(env, menu_settings_env, changes.c_str(), true);
    };
    SDL_Process* child = from_menu ? window::start_with_display_mode(command.data(), preferences)
                                  : SDL_CreateProcess(command.data(), false);
    if (!child) {
        std::fprintf(stderr, "ra2: cannot open the %s: %s\n", what, SDL_GetError());
        return 1;
    }
    if (from_menu) ShowWindow(MainWindow, SW_HIDE);
    int code = 1;
    if (from_menu) {
        while (!SDL_WaitProcess(child, false, &code)) {
            Windows_Message_Handler();
            SDL_Delay(25);
        }
        if (MainWindow) ShowWindow(MainWindow, SW_SHOWNORMAL);
    } else if (!SDL_WaitProcess(child, true, &code)) {
        std::fprintf(stderr, "ra2: cannot wait for the %s: %s\n", what, SDL_GetError());
        code = 1;
    }
    SDL_DestroyProcess(child);
    return code;
}

int launch_trial(int count, const char* const* args, bool from_menu)
{
    auto command = runner();
    if (count) command.insert(command.end(), args, args + count);
    return run_child(command, from_menu, "trial");
}

int launch_installed_campaign(const std::string& root, const std::string& id, bool resume)
{
    if (root.empty() || id.empty()) return 1;
    // The portable script selects its own loader. A direct launch uses
    // this executable, not the separate training scenario builder.
    const char* script = std::getenv("RA2_TRIAL_RUNNER");
    std::vector<const char*> command{script && *script ? script : "/proc/self/exe",
                                     "--game-dir", root.c_str()};
    if (const char* lang = std::getenv("RA2_LANGUAGE"); lang &&
        (std::string_view(lang) == "en" || std::string_view(lang) == "zh"))
        command.insert(command.end(), {"--language", lang});
    command.insert(command.end(), {resume ? "--resume-campaign" : "--play-campaign", id.c_str()});
    return run_child(command, true, "campaign");
}
}
