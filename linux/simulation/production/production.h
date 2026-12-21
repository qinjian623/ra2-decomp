// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include "../units/encounter.h"

namespace ra2::simulation::production {
enum class Item { barracks, workshop, infantry, vehicle, refinery, power, harvester, yard, none };
enum class Phase { locked, available, working, funds, paused, ready, placed };
enum class Outcome { training, running, victory, defeat, draw };

struct Offer {
    Phase phase = Phase::locked;
    int cost = 0, count = 0, percent = 0;
    int width = 1, height = 1;
};
struct Actor {
    Item item;
    int index;
    double x, y;
    int width, height;
    bool moving;
    int health = 0, maximum = 0;
    bool repairing = false, selling = false;
    int cargo = 0;
    int id = -1;
    bool enemy = false, targeting = false;
    const char* mission = "";
    double altitude = 0;
    int group = 0; // 1..6, zero marks an ungrouped unit.
};
struct Deposit {
    int x, y, amount;
};
struct State {
    int frame = 0, credits = 0;
    int supply = 0, drain = 0;
    int ore = 0, cargo = 0;
    std::array<Offer,6> offers{};
    std::vector<Deposit> deposits;
    std::vector<encounter::Tile> cells;
    std::vector<Actor> actors;
    std::vector<encounter::Position> shots;
    Outcome result = Outcome::training;
    int squads = 0;
    Item ready = Item::none;
    std::uint64_t map_id = 0;
    bool two_bases = true;

    bool finished() const { return result!=Outcome::training && result!=Outcome::running; }
};

// Only one simulation can own the original engine globals at a time.
// A selected map must outlive the field and its quick saves.
bool open(State& state, bool battle = false, const encounter::Battlefield* field = nullptr);
void close();
bool reset(State& state);
bool order(State& state, Item item);
bool suspend(State& state, Item item);
bool cancel(State& state, Item item);
bool can_place(int x, int y);
bool place(State& state, int x, int y);
bool move(State& state, Item item, int index, int x, int y);
bool attack(State& state, int id, int target);
bool guard(State& state, int id);
bool stop(State& state, int id);
constexpr int group_count = 6;
bool assign_group(State& state, int group, const std::vector<int>& members);
bool harvest(State& state);
bool repair(State& state, Item item);
bool sell(State& state, Item item);
bool step(State& state);
int view(bool self_test, const encounter::Battlefield* field = nullptr);
int skirmish(bool self_test, const encounter::Battlefield* field = nullptr);
} // namespace ra2::simulation::production
