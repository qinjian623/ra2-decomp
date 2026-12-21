// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../simulation/units/encounter.h"
#include <memory>
#include <string_view>

namespace ra2::net {
inline constexpr unsigned max_room_length = 19; // UTF-8 bytes, excluding the terminator.
bool valid_room(std::string_view room);
enum class Role { host, guest };
enum class Phase {
    idle, hosting, searching, joining, playing, finished, peer_left, timeout,
    map_mismatch, rules_mismatch, mismatch, failed
};

// Main thread only. The host controls the vehicle, the guest the infantry.
// The State and optional Battlefield must live until close or this object's destructor.
class Duel {
public:
    Duel();
    ~Duel();
    Duel(const Duel&) = delete;
    Duel& operator=(const Duel&) = delete;

    bool start(simulation::encounter::State& state, Role role, unsigned port = 35000,
               const char* room = "Duel",
               const simulation::encounter::Battlefield* field = nullptr);
    void close();

    // Pump every UI pass, including while unfocused. Allow one simulation
    // step at each clock tick. Returns true when the screen needs redrawing.
    bool poll(bool advance);
    bool move(int x, int y);
    bool attack();
    bool stop();
    Phase phase() const;
    const char* status() const;

private:
    struct Match;
    std::unique_ptr<Match> match;
};
} // namespace ra2::net
