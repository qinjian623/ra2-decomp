// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../net/duel.h"

namespace ra2::simulation::encounter {
struct MatchLabels {
    const char* status;
    const char* banner;
};

inline MatchLabels match_labels(Outcome local, const net::Duel* duel, bool paused = false)
{
    if (duel) {
        // The simulation can finish one turn before the two peers confirm
        // their results. A failed exchange must never announce a winner.
        switch (duel->phase()) {
        case net::Phase::playing:
            if (local != Outcome::running) return {"CONFIRMING", "WAITING FOR RESULT"};
            return {duel->status(), nullptr};
        case net::Phase::idle:
        case net::Phase::hosting:
        case net::Phase::searching:
        case net::Phase::joining:
            return {duel->status(), nullptr};
        case net::Phase::finished:
            break;
        default:
            return {duel->status(), duel->status()};
        }
    }
    if (local == Outcome::running) return {paused ? "PAUSED" : "LIVE", nullptr};
    return {"FINISHED", local == Outcome::vehicle ? "VEHICLE WINS" :
                        local == Outcome::infantry ? "INFANTRY WINS" : "DRAW"};
}
} // namespace ra2::simulation::encounter
