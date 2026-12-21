// SPDX-License-Identifier: GPL-3.0-or-later
#include "minimap.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "_rect.h"
#include "_tactica.h"
#include "tactical.h"
#include "techno.h"
#include "house.h"
#include "houstype.h"
#include "building.h"
#include "scenario.h"
#include "msgloop.h"
#include <cstdio>
#include <vector>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "minimap:%d: %s\n", __LINE__, #test); return false; } } while (false)

namespace ra2::game {
bool Minimap::exercise(pixels::Canvas panel, bool (*redraw)())
{
    using namespace pixels;
    auto pump = [&] {
        Windows_Message_Handler();
        return redraw();
    };
    auto click = [&](int x, int y, Uint8 button = SDL_BUTTON_LEFT) {
        return events::push_click(SDL_Point{left()+x, y}, button) && pump();
    };
    auto count = [&](Color ink) {
        int n = 0;
        for (int y = image.y; y < image.y + image.h; ++y) {
            auto row = panel.pixels + y*panel.pitch + image.x;
            n += std::count(row, row+image.w, ink);
        }
        return n;
    };
    CHECK(!open && redraw());
    CHECK(events::push_key(SDL_SCANCODE_M) && pump() && open && image.w > 0 && image.h > 0);
    CHECK(count(cyan) && count(paper));
    const auto a = TacticalMap->Get_Tactical_Position();
    const int x = image.x + image.w - 6, y = image.y + image.h - 6;
    CHECK(click(x, y) && open && !pending && !dragging);
    auto expected = Point2D(world.x + (2*(x-image.x)+1)*world.w/(2*image.w),
                            world.y + (2*(y-image.y)+1)*world.h/(2*image.h));
    TacticalMap->Clamp_To_Tactical_Rect(expected);
    const auto b = TacticalMap->Get_Tactical_Position();
    CHECK(b.X == expected.X && b.Y == expected.Y && (a.X != b.X || a.Y != b.Y));
    // Drag in logical panel coordinates, allowing SDL to convert through
    // the same window scaling as real pointer events.
    int windows = 0;
    SDL_Window** list = SDL_GetWindows(&windows);
    CHECK(list && windows == 1);
    const auto id = SDL_GetWindowID(list[0]);
    SDL_free(list);
    SDL_Event press{};
    press.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    press.button.windowID = id;
    press.button.down = true;
    press.button.button = SDL_BUTTON_LEFT;
    CHECK(window::to_window(left()+x, y, &press.button.x, &press.button.y));
    CHECK(SDL_PushEvent(&press) && pump() && dragging);
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = id;
    CHECK(window::to_window(left()+image.x+5, image.y+5, &motion.motion.x, &motion.motion.y));
    CHECK(SDL_PushEvent(&motion) && pump() && dragging);
    press.type = SDL_EVENT_MOUSE_BUTTON_UP;
    press.button.down = false;
    press.button.x = motion.motion.x;
    press.button.y = motion.motion.y;
    CHECK(SDL_PushEvent(&press) && pump() && !dragging);
    const auto c = TacticalMap->Get_Tactical_Position();
    CHECK(c.X < b.X || c.Y < b.Y);
    // Non-player markers require both visibility and explored ground.
    std::vector<TechnoClass*> others;
    TechnoClass* opponent = nullptr;
    BuildingClass *shelter = nullptr, *site = nullptr;
    for (int i = 0; i < Technos.Count(); ++i) {
        auto p = Technos[i];
        if (!p->House || p->House == PlayerPtr || !p->IsDiscoveredByPlayer) continue;
        others.push_back(p);
        if (!p->House->Class->IsMultiplayPassive) {
            if (!opponent) opponent = p;
        } else if (p->Fetch_RTTI() == RTTI_BUILDING) {
            auto* b = static_cast<BuildingClass*>(p);
            if (b->Class->CanBeOccupied) shelter = b;
            if (b->Class->NeedsEngineer) site = b;
        }
    }
    const Color enemy = rgb(0xff7669), neutral = rgb(0xc4bdde);
    CHECK(opponent && count(enemy));
    const auto p = TacticalMap->Coord_To_Pixel_Absolute(opponent->Center_Coord());
    const auto marker = project(p.X, p.Y);
    CHECK(click(marker.x, marker.y));
    auto focus = p;
    TacticalMap->Clamp_To_Tactical_Rect(focus);
    const auto camera = TacticalMap->Get_Tactical_Position();
    CHECK(std::abs(focus.X - camera.X) <= 1 + world.w/image.w);
    CHECK(std::abs(focus.Y - camera.Y) <= 1 + world.h/image.h);
    for (auto p : others) p->IsDiscoveredByPlayer = false;
    draw(panel);
    CHECK(!count(enemy) && !count(neutral));
    for (auto p : others) p->IsDiscoveredByPlayer = true;
    draw(panel);
    CHECK(count(enemy));
    const auto visible = ground;
    std::vector<CellClass*> explored;
    Map.Reset_Iterator();
    while (auto p = Map.Iterate()) if (p->IsMapped) explored.push_back(p);
    CHECK(!explored.empty());
    for (auto p : explored) p->IsMapped = false;
    terrain();
    draw(panel);
    CHECK(!count(enemy) && !count(neutral) && count(cyan));
    CHECK(std::all_of(ground.begin(), ground.end(), [&](Color c) { return c == ground[0]; }));
    const Color hidden = ground[0];
    auto known = std::find_if(visible.begin(), visible.end(), [=](Color c) { return c != hidden; });
    CHECK(known != visible.end());
    CHECK(std::any_of(known, visible.end(), [=](Color c) { return c != hidden && c != *known; }));
    for (auto p : explored) p->IsMapped = true;
    terrain();
    CHECK(ground == visible);
    if (site || shelter) {
        CHECK(site && shelter);
        auto marker_color = [&](BuildingClass* building) -> Color {
            const auto pos = TacticalMap->Coord_To_Pixel_Absolute(building->Center_Coord());
            const auto dot = project(pos.X, pos.Y);
            if (!SDL_PointInRect(&dot, &image)) return 0;
            return panel.pixels[dot.y * panel.pitch + dot.x];
        };
        draw(panel);
        CHECK(marker_color(shelter) == neutral && marker_color(site) == neutral);
        site->IsDiscoveredByPlayer = false;
        draw(panel);
        const Color background = marker_color(site);
        CHECK(background != neutral && background != enemy && background != cyan);
        site->IsDiscoveredByPlayer = true;
        // Test the map's fog and the building's own radar check independently.
        auto& cell = Map[site->Center_Coord().As_Cell()];
        CHECK(!Scen->Special.IsFogOfWar && !site->IsFogged);
        const bool was_fogged = cell.IsFogged;
        Scen->Special.IsFogOfWar = true;
        cell.IsFogged = true;
        draw(panel);
        CHECK(marker_color(site) == background && marker_color(shelter) == neutral);
        cell.IsFogged = was_fogged;
        Scen->Special.IsFogOfWar = false;
        site->IsFogged = true;
        draw(panel);
        CHECK(marker_color(site) == background && marker_color(shelter) == neutral);
        site->IsFogged = false;
        CHECK(site->Captured(opponent->House, false));
        draw(panel);
        CHECK(marker_color(site) == enemy && marker_color(shelter) == neutral);
        CHECK(site->Captured(PlayerPtr, false));
        draw(panel);
        CHECK(marker_color(site) == cyan && marker_color(shelter) == neutral);
        std::puts("ra2: minimap neutral shelter and site, fog, radar and capture OK");
    }
    CHECK(click(image.x, image.y, SDL_BUTTON_RIGHT) && !open);
    CHECK(click(toggle.x + 12, toggle.y + 7) && open);
    CHECK(click(toggle.x + 12, toggle.y + 7) && !open);
    CHECK(events::push_key(SDL_SCANCODE_M) && pump() && open);
    CHECK(events::push_key(SDL_SCANCODE_M) && pump() && !open);
    std::puts("ra2: minimap controls, elevation, shroud, visibility and viewport OK");
    return true;
}
} // namespace ra2::game
