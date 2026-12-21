// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <vector>
#include <cstdint>
#include <string>

namespace ra2::simulation::encounter {

struct Battlefield;
// A stable identifier for detecting different maps or installed terrain
// definitions. No game must be open to compute it.
std::uint64_t terrain_id(const Battlefield& field);
struct Position {
    double x, y, altitude;
};
struct Unit {
    Position position{};
    int x = 0, y = 0;
    int health = 0, maximum = 0;
    unsigned facing = 0;
    const char* mission = "";
    bool moving = false, targeting = false;
    int walked = 0;
};
struct Tile {
    int x, y;
    bool local;
    int height = 0;
    bool water = false, rock = false;
};
enum class Side { vehicle, infantry };
enum class Outcome { running, vehicle, infantry, draw };
struct State {
    std::vector<Tile> cells;
    std::vector<Position> shots;
    Unit vehicle, infantry;
    int frame = 0;
    Outcome result = Outcome::running;
};

// One original game world at a time on the main thread. The snapshot never
// exposes engine-owned pointers to units, which may disappear during a tick.
bool open(State& state, const Battlefield* field = nullptr);
bool open_duel(State& state, const Battlefield* field = nullptr);
bool move(State& state, Side side, int x, int y);
bool attack(State& state, Side side);
bool stop(State& state, Side side);
void close();
bool reset(State& state);
bool move(State& state, int x, int y);
bool attack(State& state);
bool stop(State& state);
bool step(State& state);

struct Match {
    bool guest = false;
    unsigned port = 35000;
    std::string room = "Duel";
};
int view(bool self_test, int stop_key = 'S', const Match* match = nullptr,
         const Battlefield* field = nullptr);
} // namespace ra2::simulation::encounter
