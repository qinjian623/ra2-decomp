// SPDX-License-Identifier: GPL-3.0-or-later
#include "duel.h"
#include "../simulation/units/encounter_result.h"
#include "../simulation/units/battlefield.h"
#include "../native/game_archive.h"
#include "game_directory.h"
#include "components.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include "always.h"
#include "geometry.h"
#include "rect.h"
#include "globals.h"
#include "keyboard.h"
#include "winstub.h"
#include "window.h"
#include "ipxmgr.h"
#include "wspipx.h"
#include "session.h"

extern bool WindowedMode;
extern KeyboardClass* Keyboard;

namespace {
using namespace ra2::net;
using namespace ra2::simulation::encounter;
const char* role;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s (WSA error %d)\n", role, __LINE__, #expr, WSAGetLastError()); \
    return false; } } while (false)

void record(std::FILE* stream, const State& state)
{
    auto position = [&](const Position& p) {
        std::fprintf(stream, " %d,%d,%d", int(p.x*256), int(p.y*256), int(p.altitude*256));
    };
    auto actor = [&](const Unit& u) {
        std::fprintf(stream, " %d,%d %d %u %s %d %d", u.x, u.y, u.health, u.facing, u.mission, u.moving, u.targeting);
        position(u.position);
    };
    std::fprintf(stream, "%d %d", state.frame, int(state.result));
    actor(state.vehicle);
    actor(state.infantry);
    for (auto& shot : state.shots) position(shot);
    std::fputc('\n', stream);
}

bool run(Role role_id, unsigned port, const std::string& mode, const char* sample)
{
    const bool host = role_id == Role::host;
    const bool mapped = mode.rfind("map", 0) == 0;
    const bool reject = mapped && mode != "map" && !sample;
    Battlefield field;
    std::unique_ptr<ra2::game::Packages> packages;
    if (mapped && (host || mode != "map-default")) {
        CHECK(ra2::platform::set_game_directory(sample ? "." : role));
        field.map = ra2::game::load_landscape(sample ? sample : host ? "host.map" : "guest.mpr");
        CHECK(field.map.starts.size() >= 2);
        packages = std::make_unique<ra2::game::Packages>();
        packages->mount_core();
        for (const auto& name : ra2::tiles::theater_archives(field.map.theater.c_str()))
            packages->optional(name.c_str());
        ra2::tiles::TerrainCatalog ground(field.map.theater.c_str());
        for (const auto& tile : field.map.tiles) {
            auto info = ground.lookup(tile.tile, tile.subtile);
            if (info) ++field.known;
            field.terrain.push_back(info);
        }
        CHECK(sample || field.known > 0);
    }
    State state;
    Duel duel;
    constexpr char direct[] = " 红队𠀀 蓝队a";
    static_assert(sizeof(direct) == max_room_length + 1);
    CHECK(valid_room(direct) && valid_room(" A b! ") && valid_room(std::string(max_room_length, 'X')));
    CHECK(!valid_room(std::string_view("A\0B", 3)));
    for (const char* bad : {"", "XXXXXXXXXXXXXXXXXXXX", " 红队𠀀 蓝队ab", "红\n队", "红\u200b队",
                             "红\u202e队", "红\ufe0f队", "红\u00a0队", "红\xf0\xa0\x80"}) {
        CHECK(!duel.start(state, role_id, port, bad));
        CHECK(duel.phase() == Phase::failed && !GameActive && !PacketTransport);
        duel.close();
    }
    const auto old_type = Session.Type;
    const std::string room = mode == "direct" ? direct : "Field";
    if (!host && mode == "direct") {
        // A client looking for another room must not be paired, even on
        // the same port and while a host is already waiting for a guest.
        CHECK(duel.start(state, role_id, port, " 红队𠀀 蓝队A"));
        const auto end = SDL_GetTicks() + 120;
        do {
            duel.poll(true);
            CHECK(duel.phase() == Phase::searching && !state.frame);
            SDL_Delay(1);
        } while (SDL_GetTicks() < end);
        duel.close();
    }
    CHECK(duel.start(state, role_id, port, room.c_str(), packages ? &field : nullptr));
    if (packages) {
        CHECK(state.cells.size() == field.map.tiles.size());
        CHECK(state.vehicle.x == field.map.starts[0].x && state.vehicle.y == field.map.starts[0].y);
        CHECK(state.infantry.x == field.map.starts[1].x && state.infantry.y == field.map.starts[1].y);
        if (!sample && !reject) {
            CHECK(state.vehicle.x == 14 && state.vehicle.y == 18);
            CHECK(state.infantry.x == 21 && state.infantry.y == 20);
            bool elevated = false;
            for (const auto& cell : state.cells)
                if (cell.x == 16 && cell.y == 17 && cell.height == 3) elevated = true;
            CHECK(elevated);
        }
    }
    CHECK(state.frame == 0 && !duel.attack() && !duel.move(14,24));
    CHECK(duel.phase() == (host ? Phase::hosting : Phase::searching));
    CHECK(!duel.start(state, role_id, port) && GameActive);
    if (host) {
        std::puts("ready");
        std::fflush(stdout);
    }
    auto* stream = sample ? std::tmpfile() : std::fopen(host ? "host.trace" : "guest.trace", "w");
    CHECK(stream);
    struct File { std::FILE* f; ~File() { std::fclose(f); } } file{stream};
    int issued = -1;
    bool joined = false, played = false, moved = false, stopped = false, fired = false;
    bool confirming = false;
    auto start = SDL_GetTicks();
    unsigned loops = 0;
    // Allow the full five-second silence timeout after a complete match.
    const auto limit = mode == "final-disconnect" ? 15000u : 10000u;
    while (SDL_GetTicks() - start < limit) {
        while (MainWindow && Keyboard->Check()) Keyboard->Get();
        CHECK(MainWindow);
        joined |= duel.phase() == Phase::joining;
        if (duel.phase() == Phase::playing && state.frame != issued) {
            CHECK(!reject);
            played = true;
            issued = state.frame;
            record(stream, state);
            const auto labels = match_labels(state.result, &duel);
            if (state.result != Outcome::running) {
                // The last simulation step runs before the final turn is sent.
                CHECK(!std::strcmp(labels.status, "CONFIRMING"));
                CHECK(labels.banner && !std::strcmp(labels.banner, "WAITING FOR RESULT"));
                confirming = true;
                if (!host && mode == "final-disconnect") _exit(0);
                if (!host && mode == "final-mismatch") ++state.vehicle.health;
            } else CHECK(!labels.banner);
            if (sample) {
                // An external map can be much larger than the generated test.
                // Exchange orders and compare the first 24 frames without
                // requiring a route to the other side of the map.
                if (issued == 0) CHECK(duel.attack());
                if (issued >= 24) break;
                duel.poll(true);
                SDL_Delay(1);
                continue;
            }
            if (issued == 0) {
                CHECK(!duel.move(-1, 20) && !duel.move(65553, 20));
                const auto& enemy = host ? state.infantry : state.vehicle;
                CHECK(!duel.move(enemy.x, enemy.y));
                CHECK(duel.move(host ? 14 : 21, 24));
            }
            if (state.vehicle.moving && state.infantry.moving) moved = true;
            if (issued == 20) {
                if (!host && mode == "leave") {
                    duel.close();
                    CHECK(!PacketTransport && !GameActive);
                    return true;
                }
                if (!host && mode == "disconnect") _exit(0);
                if (!host && mode == "mismatch") --state.vehicle.health;
                CHECK(duel.stop());
            }
            if (issued > 20 && !state.vehicle.moving && !state.infantry.moving) stopped = true;
            if (issued == 80) CHECK(duel.attack());
            fired |= !state.shots.empty();
            CHECK(issued < 900);
        }
        duel.poll(host || ++loops % 2 == 0);
        if (duel.phase() != Phase::hosting && duel.phase() != Phase::searching &&
            duel.phase() != Phase::joining && duel.phase() != Phase::playing) break;
        SDL_Delay(1);
    }
    std::fprintf(stderr, "%s %s: %s at frame %d, vehicle %d HP, infantry %d HP\n",
                 role, mode.c_str(), duel.status(), state.frame, state.vehicle.health, state.infantry.health);
    if (reject) {
        CHECK(!played && !state.frame && !Ipx.Num_Connections());
        CHECK(duel.phase() == (mode == "map-rules" ? Phase::rules_mismatch : Phase::map_mismatch));
        CHECK(!std::strcmp(duel.status(), mode == "map-rules" ? "RULES MISMATCH" : "MAP MISMATCH"));
    } else CHECK(joined && played);
    if (sample) {
        CHECK(state.frame >= 23 && (duel.phase() == Phase::playing || duel.phase() == Phase::peer_left));
        duel.close();
        return true;
    }
    if (mode == "final-disconnect" || mode == "final-mismatch")
        CHECK(confirming && state.result != Outcome::running);
    if (mode == "leave") CHECK(duel.phase() == Phase::peer_left);
    else if (mode == "disconnect" || mode == "final-disconnect") CHECK(duel.phase() == Phase::timeout);
    else if (mode == "mismatch" || mode == "final-mismatch") CHECK(duel.phase() == Phase::mismatch);
    else if (!reject) {
        CHECK(duel.phase() == Phase::finished && state.result != Outcome::running);
        CHECK(moved && stopped && fired && state.vehicle.health < 220 && state.infantry.health < 120);
    }
    const auto labels = match_labels(state.result, &duel);
    CHECK(labels.banner && !std::strcmp(labels.status, duel.status()));
    if (duel.phase() == Phase::finished) {
        const char* winner = state.result == Outcome::vehicle ? "VEHICLE WINS" :
                             state.result == Outcome::infantry ? "INFANTRY WINS" : "DRAW";
        CHECK(confirming && !std::strcmp(labels.banner, winner));
        const auto standalone = match_labels(state.result, nullptr);
        CHECK(standalone.banner && !std::strcmp(standalone.banner, winner));
    } else {
        CHECK(!std::strcmp(labels.banner, duel.status()));
        // An exit can be received in the same poll as the last local turn.
        const auto late = match_labels(Outcome::vehicle, &duel);
        CHECK(late.banner && !std::strcmp(late.banner, duel.status()));
    }
    CHECK(!duel.stop() && !duel.attack() && !duel.move(14,24));
    if (mode == "direct") {
        CHECK(!std::strcmp(Session.Handle, direct));
        CHECK(!std::memcmp(Session.GameName, L" 红队𠀀 蓝队a", sizeof(L" 红队𠀀 蓝队a")));
    }
    duel.close();
    CHECK(!GameActive && !PacketTransport && !Ipx.Num_Connections() && Session.Type == old_type);
    CHECK(duel.start(state, role_id, port, "Again"));
    CHECK(!state.frame && duel.phase() == (host ? Phase::hosting : Phase::searching));
    duel.close();
    CHECK(duel.phase() == Phase::idle && !GameActive && !PacketTransport);
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 4 && !(argc == 5 && !std::strcmp(argv[3], "map-sample"))) return 2;
    role = argv[1];
    const bool host = !std::strcmp(role, "host");
    if (!host && std::strcmp(role, "guest")) return 2;
    unsetenv("RA2_IPX_LOCAL");
    unsetenv("RA2_IPX_PEERS");
    if (!std::strcmp(argv[3], "direct")) {
        setenv("RA2_IPX_LOCAL", host ? "127.0.0.2" : "127.0.0.3", 1);
        setenv("RA2_IPX_PEERS", host ? "127.0.0.3" : "127.0.0.2", 1);
    }
    ra2::EngineComponents components;
    if (!components || !ra2::window::initialize()) return 1;
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    WindowedMode = GameInFocus = true;
    Create_Main_Window(ProgramInstance, SW_SHOWNORMAL, 960, 640);
    bool ok = MainWindow && run(host ? Role::host : Role::guest, std::atoi(argv[2]), argv[3], argc == 5 ? argv[4] : nullptr);
    if (MainWindow) DestroyWindow(MainWindow);
    Keyboard = nullptr;
    ra2::window::shutdown();
    return ok ? 0 : 1;
}
