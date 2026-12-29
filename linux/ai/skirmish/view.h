// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <string>

class Coord;

namespace ra2::bot {
// Begin a new episode, including a restart on the same map at frame zero.
void reset_view();
// Refresh once per simulation frame, even between player decisions.
void refresh_view();
// Follow one of our visible units or its transport. Only keep the public handle.
bool camera_point(const std::string& name, int& selected, Coord& aim);
void write_view(std::ostream& out, bool action_flags = false);
// Placement, production and the map must agree about which cells are visible.
bool surveyed(int x, int y);
// Current player's visible cells only. ore entries are [x,y,load units,ore type].
// Terrain runs are [y,first x,last x,kind], with both endpoints included.
// Optional sight uses the same intervals with 0=unexplored, 1=fog, 2=visible.
void write_survey(std::ostream& out, bool vision = false);
// Training labels only. Callers must enforce opt-in. Negative ids never name
// a controllable unit. With terrain, include the full map and local sight.
void write_world(std::ostream& out, bool terrain);
// check_only validates the same local order without adding it to the queue.
const char* command(const std::string& line, bool check_only = false);
} // namespace ra2::bot
