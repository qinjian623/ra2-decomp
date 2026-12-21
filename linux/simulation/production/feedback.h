// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "replay.h"

namespace ra2::simulation::production {
// Create after opening the field, destroy before closing it. The game audio
// library belongs to the view, so restarting a match keeps the same mixer.
class Feedback {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Feedback(const std::vector<encounter::Tile>& cells,
                      const char* vehicle = nullptr, const char* infantry = nullptr);
    ~Feedback();
    void poll();
    // Stop audio before replacing the field or replaying an order log.
    // Attach again even if loading was cancelled and the old field survived.
    void silence();
    void attach(const std::vector<encounter::Tile>& cells);
    // Coordinates of cell (0,0) relative to the visible 60x30 map area.
    void viewport(int origin_x, int origin_y, int width, int height);

    void order(Action action, Item item, bool busy);
    void changed(const State& state, Item previous, Outcome outcome);
    void select(int id);
    void move(int id);
    void attack(int id);
    void move(encounter::Side side);
    void attack(encounter::Side side);
};
} // namespace ra2::simulation::production
