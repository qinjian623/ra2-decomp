// SPDX-License-Identifier: GPL-3.0-or-later
// Installed offline battles. Each worker can observe and command one seat only.
#include "battle.h"
#include "arsenal.h"
#include "capture.h"
#include "production.h"
#include "peers.h"
#include "setup.h"
#include "view.h"
#include "../../native/installed_game.h"
#include "game_directory.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <charconv>
#include <iostream>
#include <limits>
#include <numeric>
#include <sstream>
#include <string>
#include <string_view>
#include "always.h"
#include "components.h"
#include "globals.h"
#include "geometry.h"
#include "conquer.h"
#include "goptions.h"
#include "house.h"
#include "mainloop.h"
#include "rules.h"
#include "_rules.h"
#include "scenario.h"
#include "session.h"

extern bool OfflineBattleDisplay;

namespace ra2::bot {
namespace {
enum class Catalog { none, maps, countries };
struct Request {
    std::string map;
    std::string follow;
    std::string player = "Russians";
    std::string enemy = "Americans";
    int seed = 12345;
    int pipe = -1;
    int seat = -1, peer = -1;
    bool swap = false, fog = false, reusable = false, labels = false, snapshots = false;
    Catalog catalog = Catalog::none;
};
Request request;

bool number(std::string_view value, int& result)
{
    if (value.empty() || value[0] < '0' || value[0] > '9') return false;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

void reply(const std::string& payload)
{
    // The retail engine also writes plain text diagnostic messages to stdout.
    std::cout << "\n@SKIRMISH " << payload << std::endl;
}

const char* issue(const std::string& action, bool check_only)
{
    if (Scen->IsInputLocked) return "input_locked";
    if (action.compare(0, 8, "produce ") == 0) return produce(action.substr(8), check_only);
    if (action == "cancel_ready") return cancel_ready(check_only);
    if (action == "place") return place(-1, -1, check_only);
    const bool nearest = action.compare(0, 11, "place_near ") == 0;
    if (nearest || action.compare(0, 6, "place ") == 0) {
        const auto fields = std::string_view(action).substr(nearest ? 11 : 6);
        int x, y;
        const auto sep = fields.find(' ');
        if (sep == std::string_view::npos || !number(fields.substr(0, sep), x) ||
            !number(fields.substr(sep + 1), y)) return "invalid_arguments";
        return nearest ? place_near(x, y, check_only) : place(x, y, check_only);
    }
    return command(action, check_only);
}

const char* outcome()
{
    if (PlayerAborts || PlayerRestarts) return "aborted";
    // Both local human seats can become observers after elimination.
    // End peer play on the same simulation tick, before either view changes.
    if (request.seat >= 0) {
        const bool lost = Houses[request.seat]->IsDefeated;
        const bool won = Houses[1 - request.seat]->IsDefeated;
        if (won || lost) return won && lost ? "draw" : (won ? "victory" : "defeat");
    }
    // Let the engine settle simultaneous eliminations and set the score flags.
    if (PlayerLoses) return "defeat";
    if (PlayerWins) return "victory";
    return nullptr;
}

void score(std::ostream& out, HouseClass* house)
{
    // Same counters used by the multiplayer score dialog.
    const int units = std::accumulate(std::begin(house->UnitsKilled), std::end(house->UnitsKilled), 0);
    const int buildings = std::accumulate(std::begin(house->BuildingsKilled), std::end(house->BuildingsKilled), 0);
    out << "{\"units_killed\":" << units << ",\"buildings_killed\":" << buildings
        << ",\"units_lost\":" << house->UnitsLost << ",\"buildings_lost\":" << house->BuildingsLost
        << ",\"built\":" << house->PBQuantity.Total() + house->PUQuantity.Total()
                            + house->PIQuantity.Total() + house->PAQuantity.Total()
        << ",\"spent\":" << house->CreditsSpent
        << ",\"defeated\":" << (house->IsDefeated ? "true" : "false") << '}';
}

// Keep private measurements out of observations, including the initial one.
struct Report {
    int first_ai = -1, peak_buildings = 0, elimination = -1;
    void update()
    {
        if (first_ai < 0 && Houses[1]->IsAITriggersOn) first_ai = Frame;
        if (Houses[1]->CurBuildings > peak_buildings) peak_buildings = Houses[1]->CurBuildings;
        if (elimination < 0 && (Houses[0]->IsDefeated || Houses[1]->IsDefeated)) elimination = Frame;
    }
    void write(std::ostream& out) const
    {
        out << ",\"report\":{\"elimination_frame\":" << elimination;
        if (request.seat >= 0) {
            out << ",\"player\":";
            score(out, Houses[request.seat]);
            out << ",\"opponent\":";
            score(out, Houses[1 - request.seat]);
            out << '}';
            return;
        }
        out << ",\"ai_enabled_frame\":" << first_ai << ",\"ai_peak_buildings\":"
            << peak_buildings << ",\"ai_iq\":" << Houses[1]->IQ << ",\"triggers\":" << AITriggerTypes.Count()
            << ",\"teams\":" << TeamTypes.Count() << ",\"scripts\":" << ScriptTypes.Count() << ",\"player\":";
        score(out, Houses[0]);
        out << ",\"computer\":";
        score(out, Houses[1]);
        out << '}';
    }
};

void respond(std::ostringstream& out, const Report& report, const char* result)
{
    out << "],\"frame\":" << Frame << ",\"result\":\"" << (result ? result : "running") << '"';
    if (result) report.write(out);
    else {
        out << ",\"obs\":";
        write_view(out, request.reusable);
        out << ",\"production\":";
        write_production(out);
    }
    out << '}';
    reply(out.str());
}

bool synchronized_position()
{
    if (request.peer >= 0) {
        if (const auto* error = check_position(request.peer)) {
            reply(std::string("{\"error\":\"") + error + "\"}");
            return false;
        }
    }
    return true;
}

void orders(std::ostream& out, const std::string& line, bool check_only)
{
    const auto tab = line.find('\t');
    for (auto pos = tab; pos != std::string::npos;) {
        const auto next = line.find('\t', pos + 1);
        if (pos != tab) out << ',';
        const char* error = issue(line.substr(pos + 1, next - pos - 1), check_only);
        if (error) out << '"' << error << '"';
        else out << "null";
        pos = next;
    }
}

int play(int)
{
    std::ostringstream info;
    if (request.catalog != Catalog::none) {
        if (request.catalog == Catalog::maps) list_maps(info);
        else if (!list_countries(info)) return 1;
        reply(info.str());
        return 0;
    }
    struct Players {
        ~Players() {
            for (int i = 0; i < Session.Players.Count(); ++i) delete Session.Players[i];
            Session.Players.Clear();
        }
    } players;
    if (!start_match(request.map, request.seed, request.swap, request.player, request.enemy, request.follow,
                     request.fog, request.seat, info))
        return 1;
    if (request.peer < 0 && (!Rule || Houses[1]->IQ != Rule->MaxIQ || !AITriggerTypes.Count() ||
        !TeamTypes.Count() || !ScriptTypes.Count() || !TaskForces.Count())) {
        std::cerr << "ra2: expected an active full-strength skirmish AI and loaded AI tables\n";
        return 1;
    }
    // Fastest skirmish speed, for both players. Keep all render and logic ticks.
    Options.GameSpeed = 0;
    Options.InGameMusic = false;
    Capture movie;
    if (!movie.attach(request.pipe)) {
        std::cerr << "ra2: cannot attach the local display or encoder pipe\n";
        return 1;
    }
    Report report;
    bool finished = false;
    reset_view();
    refresh_view();
    if (!synchronized_position()) return 1;
    std::ostringstream initial;
    initial << "{\"match\":" << info.str() << ",\"orders\":[";
    respond(initial, report, nullptr);

    // The longest legal order fits in 46 bytes. A full 512-candidate
    // read-only mask fits in a single request. Actual orders stay capped at 64.
    char buffer[32769];
    for (;;) {
        if (!std::cin.getline(buffer, sizeof buffer)) {
            if (std::cin.eof() || std::cin.bad()) break;
            // Consume the rest of an oversized request without allocating a
            // second buffer or interpreting fragments as game commands.
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            reply(R"({"error":"request_too_large"})");
            continue;
        }
        // gcount includes the newline, except for a final line ending at EOF.
        const std::string line(buffer, std::cin.gcount() - (std::cin.eof() ? 0 : 1));
        if (line == "quit") return 0;
        if (line.compare(0, 6, "reset ") == 0) {
            int seed;
            if (!request.reusable || !number(std::string_view(line).substr(6), seed)) {
                reply(R"({"error":"invalid_reset"})");
                continue;
            }
            if (request.peer >= 0 && !sync_reset(request.peer, seed)) {
                reply(R"({"error":"reset_mismatch"})");
                return 1;
            }
            reset_view();
            if (!restart_match(seed, request.seat)) return 1;
            movie.reset();
            report = Report{};
            finished = false;
            refresh_view();
            if (!synchronized_position()) return 1;
            std::ostringstream out;
            out << "{\"seed\":" << seed << ",\"orders\":[";
            respond(out, report, nullptr);
            continue;
        }
        if (line == "world" || line == "world terrain") {
            if (!request.labels) reply(R"({"error":"labels_disabled"})");
            else {
                std::ostringstream world;
                write_world(world, line == "world terrain");
                reply(world.str());
            }
            continue;
        }
        if (finished) {
            reply(R"({"error":"episode_finished"})");
            continue;
        }
        if (line == "screen") {
            // Pixel data travels only down the client's separate anonymous
            // pipe. No screenshots of the observer view after elimination.
            if (!request.snapshots || Session.MultiplayerObserver || PlayerPtr->IsDefeated) {
                reply(R"({"error":"screen_disabled"})");
                continue;
            }
            const bool ready = Frame > 0 && movie.ready();
            reply(ready ? R"({"rgb565le":960000})" : R"({"rgb565le":0})");
            if (ready && !movie.write_frame(false)) return 1;
            continue;
        }
        if (line == "arsenal") {
            std::ostringstream types;
            write_arsenal(types);
            reply(types.str());
            continue;
        }
        if (line == "survey") {
            std::ostringstream survey;
            survey << "{\"terrain\":";
            write_survey(survey, request.reusable || request.fog);
            survey << ",\"sites\":";
            write_sites(survey);
            survey << '}';
            reply(survey.str());
            continue;
        }
        const auto tab = line.find('\t');
        const auto step = std::string_view(line).substr(0, tab);
        if (std::count(line.begin(), line.end(), '\t') > (step == "validate" ? 512 : 64)) {
            reply(R"({"error":"request_too_large"})");
            continue;
        }
        int count;
        if (step == "validate") {
            std::ostringstream mask;
            mask << "{\"orders\":[";
            orders(mask, line, true);
            mask << "]}";
            reply(mask.str());
            continue;
        }
        if (step.substr(0, 5) != "step " || !number(step.substr(5), count) || count < 1 || count > 4096) {
            reply(R"({"error":"invalid_step"})");
            continue;
        }
        std::ostringstream out;
        out << "{\"orders\":[";
        orders(out, line, false);
        const char* result = nullptr;
        // Eliminated players enter observer mode. Never give this view to
        // the policy. Run the score delay with no orders until Main_Loop
        // signals the actual result, even if this extends the final step.
        for (int i = 0; i < count || report.elimination >= 0; ++i) {
            const int before = Frame;
            if (report.elimination < 0) movie.follow(request.swap ^ (request.seat == 1), request.follow);
            bool running;
            if (request.peer < 0) running = !Main_Loop();
            else if (!paired_frame(request.peer, count - i, running)) {
                reply(R"({"error":"order_exchange_failed"})");
                return 1;
            }
            if (!request.snapshots && Frame == before + 1 && !movie.write_frame()) {
                std::cerr << "ra2: could not write frame " << Frame << '\n';
                return 1;
            }
            report.update();
            result = outcome();
            if (result) break;
            if (report.elimination < 0) refresh_view();
            if (!running || !GameActive || Frame != before + 1 || PlayerPtr != Houses[std::max(0, request.seat)] ||
                (report.elimination >= 0 && Frame - report.elimination > 4096)) {
                std::cerr << "ra2: match stopped unexpectedly at frame " << Frame << '\n';
                return 1;
            }
        }
        if (!synchronized_position()) return 1;
        respond(out, report, result);
        finished = result != nullptr;
        if (finished && !request.reusable) return 0;
    }
    return 0;
}
} // namespace

int run(const char* directory, int argc, char** argv)
{
    for (int i = 0; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--list-maps" && argc == 1) request.catalog = Catalog::maps;
        else if (arg == "--list-countries" && argc == 1) request.catalog = Catalog::countries;
        else if (arg == "--player" && i + 1 < argc && *argv[i + 1]) request.player = argv[++i];
        else if (arg == "--enemy" && i + 1 < argc && *argv[i + 1]) request.enemy = argv[++i];
        else if (arg == "--follow" && i + 1 < argc) {
            request.follow = argv[++i];
            if (request.follow.empty() || request.follow.size() > 32 || request.follow.front() == '-' ||
                request.follow.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
                return 64;
        }
        else if ((arg == "--capture-fd" || arg == "--screen-fd") && request.pipe < 0 &&
                 i + 1 < argc && number(argv[i + 1], request.pipe)) {
            request.snapshots = arg == "--screen-fd";
            ++i;
        }
        else if (arg == "--seed" && i + 1 < argc && number(argv[i + 1], request.seed)) ++i;
        else if (arg == "--map" && i + 1 < argc && *argv[i + 1]) request.map = argv[++i];
        else if (arg == "--swap") request.swap = true;
        else if (arg == "--reuse") request.reusable = true;
        else if (arg == "--fog") request.fog = true;
        else if (arg == "--labels") request.labels = true;
        else if (arg == "--peer" && request.peer < 0 && i + 2 < argc &&
                 number(argv[i + 1], request.seat) && request.seat <= 1 &&
                 number(argv[i + 2], request.peer) && private_link(request.peer)) i += 2;
        else return 64;
    }
    if (request.peer >= 0 && (!request.reusable || (request.pipe >= 0 && !request.snapshots))) return 64;
    if (!*directory || !platform::set_game_directory(directory)) {
        std::cerr << "ra2: cannot open installation directory\n";
        return 1;
    }
    if (!game::installed_menu_available()) {
        std::cerr << "ra2: missing RA2MD.MIX in the specified installation\n";
        return 1;
    }
    // Stay off the user's desktop even when run from a graphical session.
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    EngineComponents components;
    if (!components) return 1;
    OfflineBattleDisplay = true;
    const int status = game::play_installed_menu(true, play, 2);
    OfflineBattleDisplay = false;
    return status;
}
} // namespace ra2::bot
