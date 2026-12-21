// SPDX-License-Identifier: GPL-3.0-or-later
#include "terrain_board.h"
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace ra2::simulation;

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #condition); \
        return false; \
    } \
} while (false)

bool same(Point a, Point b)
{
    return a.x == b.x && a.y == b.y;
}

bool at_start(const Board &board)
{
    return !board.walking && !board.arrived &&
           board.walker_x == board.start.x && board.walker_y == board.start.y;
}

bool check_walk(Board &board)
{
    CHECK(at_start(board) && !step_walk(board));
    CHECK(begin_walk(board));
    bool crossed = false;
    int moved = 0;
    for (int i = 0; board.walking && i < 600; ++i) {
        const double x = board.walker_x, y = board.walker_y;
        CHECK(step_walk(board));
        // The locomotor advances by fractions of a cell and chooses free spots
        // within each cell. It must pass through the ridge gap.
        const double dx = std::abs(board.walker_x - x);
        const double dy = std::abs(board.walker_y - y);
        CHECK(dx < 0.2 && dy < 0.2);
        if (dx || dy) ++moved;
        if (std::abs(board.walker_x - gap.x) < 0.5 &&
            std::abs(board.walker_y - gap.y) < 0.5) crossed = true;
    }
    CHECK(moved > 100 && crossed);
    CHECK(board.arrived && !board.walking && !step_walk(board));
    CHECK(std::abs(board.walker_x - board.goal.x) < 0.5);
    CHECK(std::abs(board.walker_y - board.goal.y) < 0.5);
    CHECK(begin_walk(board));
    for (int i = 0; i < 10; ++i) CHECK(step_walk(board));
    stop_walk(board);
    CHECK(at_start(board) && !step_walk(board));
    return true;
}

bool check_board(const Board &board, int reachable)
{
    CHECK(board.tiles.size() == 940);
    int local = 0;
    int water = 0;
    int count = 0;
    bool start = false;
    bool goal = false;
    for (const auto &tile : board.tiles) {
        local += tile.local;
        water += tile.terrain == Terrain::water;
        count += tile.reachable;
        if (tile.reachable) CHECK(tile.local && tile.terrain == Terrain::plain);
        if (same(tile.cell, board.start)) start = tile.reachable;
        if (same(tile.cell, board.goal)) goal = tile.reachable == (board.distance >= 0);
    }
    CHECK(local == 507 && water == 9 && count == reachable && start && goal);
    if (board.distance == -1) {
        CHECK(board.route.empty());
        return true;
    }
    CHECK(board.route.size() > 1);
    CHECK(same(board.route.front(), board.start) && same(board.route.back(), board.goal));
    for (std::size_t i = 0; i < board.route.size(); ++i) {
        const auto pos = board.route[i];
        CHECK(std::any_of(board.tiles.begin(), board.tiles.end(), [pos](const Tile &tile) {
            return same(pos, tile.cell) && tile.reachable;
        }));
        if (i) {
            const auto prev = board.route[i - 1];
            CHECK(!same(prev, pos) && std::abs(prev.x - pos.x) <= 1 && std::abs(prev.y - pos.y) <= 1);
        }
    }
    return true;
}

bool check_edits()
{
    Board board;
    CHECK(!toggle(board, gap));
    CHECK(open(board));
    struct Cleanup {
        ~Cleanup() { close(); }
    } cleanup;
    CHECK(!open(board));
    CHECK(board.distance == 14 && check_board(board, 474));
    CHECK(board.route.size() == 15);
    CHECK(std::any_of(board.route.begin(), board.route.end(), [](Point p) { return same(p, gap); }));
    CHECK(check_walk(board));

    // Invalid coordinates must be checked before converting to the game's short Cell.
    for (const Point p : {Point{INT_MIN, INT_MAX}, Point{65553, 26}, Point{511, 511},
                          Point{0, 0}, Point{1, 24}, Point{27, 16}}) {
        CHECK(!toggle(board, p) && !set_start(board, p) && !set_goal(board, p));
    }
    // At the north edge raising a cell changes its height-adjusted radar position.
    CHECK(toggle(board, {14, 15}) && toggle(board, {14, 15}));
    CHECK(board.distance == 14 && check_board(board, 474));
    CHECK(!toggle(board, board.start) && !toggle(board, board.goal));
    CHECK(!set_start(board, board.goal) && !set_goal(board, board.start));
    CHECK(begin_walk(board) && step_walk(board) && step_walk(board));
    CHECK(toggle(board, gap));
    CHECK(board.distance == -1 && check_board(board, 144));
    CHECK(at_start(board) && !begin_walk(board) && !step_walk(board));
    CHECK(!set_goal(board, gap));
    CHECK(toggle(board, gap) && board.distance == 14 && check_board(board, 474));
    CHECK(toggle(board, {17, 18}) && board.distance == 10 && check_board(board, 475));
    // The hierarchy estimates ten steps, but the infantry can walk nine.
    CHECK(board.route.size() == 10);

    const Point old_start = board.start;
    CHECK(begin_walk(board) && step_walk(board));
    CHECK(set_start(board, {14, 20}) && set_goal(board, {19, 18}));
    CHECK(at_start(board));
    CHECK(board.distance == 5 && check_board(board, 475));
    CHECK(toggle(board, old_start));
    CHECK(begin_walk(board) && step_walk(board));
    CHECK(reset(board) && same(board.start, old_start));
    CHECK(at_start(board) && board.distance == 14 && check_board(board, 474));

    // A shortcut across the second ridge looks shorter, but the infantry
    // cannot climb it. Only show a path whose every step is valid.
    CHECK(set_start(board, {23,8}) && set_goal(board, {24,21}));
    CHECK(toggle(board, {24,19}) && toggle(board, {25,19}) && toggle(board, {26,18}));
    CHECK(board.distance == 14 && check_board(board, 471));
    CHECK(begin_walk(board) && step_walk(board)); // Close during a step.
    return true;
}

} // namespace

int main()
{
    // Reopening exercises the lifetime of the game's global map and zone arrays.
    return check_edits() && check_edits() ? 0 : 1;
}
