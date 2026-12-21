// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "production.h"
#include <functional>

namespace ra2::simulation::production {

// Disk saves contain the player's orders on the fixed practice field. The
// in-memory Checkpoint is still the fast way to rewind in the same window.
enum class Action { order, suspend, cancel, place, move, attack, guard, stop, harvest, repair, sell, group };
enum class ReplayResult { ok, missing, read_only, io_error, incompatible, limit, cancelled, failed };

class Replay {
    struct Order {
        int frame;
        Action action;
        int subject, x, y;
        std::vector<int> members;
        bool execute(State& state) const;
        bool valid() const;
    };

    using Progress = std::function<bool(int,int)>;
    std::vector<Order> orders;
    int member_count = 0;
    bool full = false;
    void remember(Order&& order);
    ReplayResult play(State&, int frame, const Progress&) const;

public:
    // A subject is a product number or an engine-assigned unit id. A move
    // records the id, not the unit's current index in the object array.
    bool issue(State& state, Action action, int subject=0, int x=0, int y=0);
    bool issue(State& state, Action action, Item item);
    bool assign(State&, int group, const std::vector<int>& members);
    ReplayResult save(const State& state) const;
    ReplayResult load(State& state, const Progress& progress = {});
};

} // namespace ra2::simulation::production
