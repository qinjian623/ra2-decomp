// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

// Like run_skirmish_mission. The callback enters a running mission at frame 0.
// No callback runs the automated production, harvesting and save/load checks.
int run_production_mission(int (*play)() = nullptr);

// Restart the generated trial, or load one of its own GAME_NORMAL saves.
bool reset_production_mission(const char *save = nullptr);

namespace ra2::factory {
// Item 0..5 match the Linux production trial. A collector is also buildable.
enum class Item { barracks, workshop, infantry, vehicle, refinery, power, harvester,
                  pad, aircraft, shipyard, boat, ferry, engineer, watch, none };
enum class Phase { locked, available, working, funds, paused, ready, queued };

struct Offer {
    Phase phase = Phase::locked;
    int cost = 0, count = 0, percent = 0;
    int width = 1, height = 1;
    bool building = false;
    int deployed = 0;
};

struct State {
    int frame = 0, credits = 0, supply = 0, drain = 0;
    int ore = 0, cargo = 0, enemy_ships = 0;
    int aboard = 0, landed = 0;
    bool at_island = false;
    std::array<Offer, int(Item::none)> offers{};
    Item ready = Item::none;
};

// The extra production keys depend on the trial.
bool flight();
bool naval();
bool engineers();
bool defenses();
inline bool expanded() { return flight() || naval(); }
// Keep the existing air and engineer shortcuts. In a combined battle
// the rows past 10 are still available on the panel and engine tabs.
inline int land_and_air() { return (flight() ? 9 : 7) + int(engineers()); }
inline int mobile_and_docks() { return land_and_air() + (naval() ? 3 : 0); }
inline int products() { return mobile_and_docks() + int(defenses()); }
inline Item item_at(int row)
{
    if (row == mobile_and_docks()) return Item::watch;
    if (row == (flight() ? 9 : 7) && engineers()) return Item::engineer;
    if (naval() && row >= land_and_air()) return Item(int(Item::shipyard) + row - land_and_air());
    return Item(row);
}
Item product_for(int type, int id);
const char* product_name(Item item); // Internal type name, valid until the next scenario load.
// Both building factories can finish at once. Prefer the selected icon.
State state(Item preferred = Item::none);
// One Main_Loop call. False means the engine requested exit.
bool step();
// These post engine events. The result becomes visible on a later step.
bool order(Item item);
bool suspend(Item item);
bool cancel(Item item);
bool harvest();
// Map cell at the top corner of the foundation, not a screen pixel.
bool can_place(int x, int y, Item item = Item::none);
bool place(int x, int y, Item item = Item::none);
} // namespace ra2::factory
