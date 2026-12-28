// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shared setup for the generated factory trials. The game, its command
// registry and the multiplayer player list are global to the engine.
namespace ra2::trial { class Campaign; }
namespace ra2::factory {
struct Mission {
    explicit Mission(bool skirmish);
    ~Mission();
    Mission(const Mission&) = delete;
    Mission& operator=(const Mission&) = delete;
    static bool reset(bool skirmish, const char *save, trial::Campaign* campaign = nullptr, int seed = 12345);
    // A LAN match owns its session and main loop. Only bind the factory
    // controls for the lifetime of its callback.
    static bool network(bool enable);
};
} // namespace ra2::factory
