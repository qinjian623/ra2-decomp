// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "production_mission_test.h"
#include "pixels.h"
#include "window.h"
#include <SDL3/SDL.h>
#include <string>

namespace ra2::factory {
struct Harbor {
    int base_x, base_y, dock_x, dock_y, sea_x, sea_y;
};

// The local launcher suggests a reachable coast on fully visible maps.
const Harbor* harbor();

// Orders enter the game's OutList. The first render after a step reads
// the factory queues back from the current house.
class Panel {
public:
    enum class Game { factory, computer, host, guest };
private:
    const Game game;
    const bool battle;
    std::string repair_key, sell_key;
    State current;
    Item selected = Item::barracks, shortcut_site = Item::none;
    int mouse_x = -1, mouse_y = -1;
    int spot_x = -1, spot_y = -1, count = 0;
    bool valid = false;
    std::array<SDL_FPoint, 25> spots{};
    const char* notice = nullptr;
    Uint64 expires = 0, coast_until = 0;
    bool find_coast = false, center_dock = false;
    bool service_mode() const;
    void leave_service();
    void command(Item item, bool right);
    void notify(const char* text);
    void preview();
    void track_icon();
    static void outline(SDL_Renderer* renderer, void* data);

public:
    explicit Panel(Game game) : game(game), battle(game != Game::factory) {}
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;
    ~Panel() { hide(); }
    void hide();
    void reset();
    bool focus_harbor();
    bool receive(const MSG& msg, bool engine);
    bool draw_engine(pixels::Canvas canvas, bool paused, const char* note, bool custom,
                     int chapter = 0, int total = 0);
    void draw(pixels::Canvas canvas, bool paused, const char* note);
};

bool click_panel_order(Item item);

struct Exercise {
    int stage = 0, frame = -1;
    bool input(bool paused, int saved);

private:
    int action = 0, after_sale = 0;
    bool service(const State& s);
};
}
