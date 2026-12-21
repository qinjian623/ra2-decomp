// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <vector>

namespace ra2::simulation {

struct Point {
    int x;
    int y;
};

inline constexpr Point gap{17, 26};

enum class Terrain { plain, ridge, water };

struct Tile {
    Point cell; // Game cell coordinates. Project x - y horizontally and x + y vertically.
    Terrain terrain;
    bool local;     // Inside the playable area, using the unraised map footprint.
    bool reachable; // Passable and in the start's normal movement zone.
};

struct Board {
    std::vector<Tile> tiles;
    Point start{};
    Point goal{};
    int distance = -1; // Test_Cell_Walk estimate, or -1 if disconnected.
    // Find_Path steps for the infantry unit, including both endpoints. Empty if
    // the engine found no complete route. Step count may differ from distance.
    std::vector<Point> route;
    bool walking = false;
    bool arrived = false;
    // Unit position in cell coordinates. Integer positions are cell centers.
    double walker_x = 0;
    double walker_y = 0;
};

// Single-threaded, exclusive use of the game's global map. Call close after a
// successful open. Each successful operation replaces the supplied snapshot.
bool open(Board &board);
void close();
bool reset(Board &board);

// Only local cells can be edited. Endpoints must be distinct plain cells.
// Toggle switches plain and ridge, excluding the two endpoints and water.
bool toggle(Board &board, Point cell);
bool set_start(Board &board, Point cell);
bool set_goal(Board &board, Point cell);

// Advance only the infantry locomotor. No combat, map AI or game loop runs.
// Starting again and edits reset the unit to the start. step_walk returns true
// for every processed frame, including the one on which movement ends.
bool begin_walk(Board &board);
bool step_walk(Board &board);
void stop_walk(Board &board);

} // namespace ra2::simulation
