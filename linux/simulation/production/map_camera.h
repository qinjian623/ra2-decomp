// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "production.h"
#include "../units/battlefield.h"
#include "../../native/screen.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace ra2::simulation::production::detail {
struct Point {
    int x, y;
    bool operator==(Point p) const { return x==p.x && y==p.y; }
};
constexpr Point none{-1,-1};
constexpr int field_width=704, top=88, bottom=520;

// Use the TMP native 60x30 projection on supplied maps. The built-in practice
// field keeps its compact scale and Tactical::Draw_Tiles rendering.
struct Camera {
    const encounter::Battlefield* arena;
    int radius, cx=0, cy=0;
    int left=0, right=0, first=0, last=0, follow=-1;
    std::unique_ptr<tiles::Renderer> ground;
    std::unique_ptr<tiles::TacticalView> practice;
    std::vector<unsigned char> levels;
    std::vector<std::size_t> visible;
    std::size_t drawn_tiles=0;

    Camera(Surface& target, const encounter::Battlefield* map)
        : arena(map), radius(map ? 15 : 7)
    {
        if (!map) return;
        levels.resize(512*512);
        for (const auto& t : arena->map.tiles) levels[t.pos.y*512+t.pos.x]=t.height;
        if (map->known) {
            ground=std::make_unique<tiles::Renderer>(target,map->map.theater.c_str(),map->custom);
            if (!ground->valid() || !ground->set_clip(0,top,field_width,bottom-top)) ground.reset();
        }
    }

    void init(Surface& target, const State& state, bool self_test)
    {
        left=first=100000;
        right=last=-100000;
        for (const auto& c : state.cells) {
            if (arena && !c.local) continue;
            left=std::min(left,c.x-c.y);
            right=std::max(right,c.x-c.y);
            first=std::min(first,c.x+c.y-c.height);
            last=std::max(last,c.x+c.y-c.height);
        }
        if (!arena) {
            practice=std::make_unique<tiles::TacticalView>(target,self_test ? nullptr : "TEMPERATE",
                                                          0,top,field_width,bottom-top,radius);
            cx=field_width/2-radius*(left+right);
            cy=(top+bottom-radius*(first+last))/2;
        }
    }

    int level(int x, int y) const
    {
        return arena && x>=0 && x<512 && y>=0 && y<512 ? levels[y*512+x] : 0;
    }

    Point project(double x, double y, double z) const
    {
        return {cx+int(std::round((x-y)*2*radius)),cy+int(std::round((x+y-z)*radius))};
    }

    Point project(double x, double y) const
    {
        return project(x,y,level(int(x),int(y)));
    }

    Point project(const Actor& a) const
    {
        return project(a.x+(a.width-1)*0.5,a.y+(a.height-1)*0.5,arena ? a.altitude : 0);
    }

    bool on_screen(Point p, int margin=0) const
    {
        return p.x>=-margin && p.x<field_width+margin && p.y>=top-margin && p.y<bottom+margin;
    }

    void pan(const State& state, int dx, int dy)
    {
        int x=std::clamp(cx+dx,field_width/2-right*2*radius,field_width/2-left*2*radius);
        int y=std::clamp(cy+dy,(top+bottom)/2-last*radius,(top+bottom)/2-first*radius);
        if (cx==x && cy==y && !visible.empty()) return;
        cx=x;
        cy=y;
        visible.clear();
        for (std::size_t i=0; i<state.cells.size(); ++i) {
            const auto& p=state.cells[i];
            if (on_screen(project(p.x,p.y,p.height),120)) visible.push_back(i);
        }
    }

    void center(const State& state, Point p)
    {
        pan(state,field_width/2-p.x,(top+bottom)/2-p.y);
    }

    void base(const State& state, bool enemy)
    {
        follow=-1;
        if (!arena) return;
        for (const auto& a : state.actors)
            if (a.item==Item::yard && a.enemy==enemy) {
                center(state,project(a));
                return;
            }
        if (!state.deposits.empty()) center(state,project(state.deposits.front().x,state.deposits.front().y));
    }

    Point pick(const State& state, int x, int y) const
    {
        auto inside=[&](const encounter::Tile& cell) {
            auto p=project(cell.x,cell.y,cell.height);
            return cell.local && std::abs(p.x-x)+2*std::abs(p.y-y)<=2*radius;
        };
        if (arena) {
            if (!on_screen({x,y})) return none;
            // Higher foreground terrain can cover the tile behind it.
            for (auto it=visible.rbegin(); it!=visible.rend(); ++it) {
                const auto& cell=state.cells[*it];
                if (inside(cell)) return {cell.x,cell.y};
            }
        } else {
            for (const auto& cell : state.cells)
                if (inside(cell)) return {cell.x,cell.y};
        }
        return none;
    }

    bool draw(ra2::pixels::Canvas c, const State& state)
    {
        using namespace ra2::pixels;
        if (practice && practice->draw(cx,cy)) return true;
        if (ground) ground->begin_frame();
        auto draw_cell=[&](std::size_t index) {
            const auto& cell=state.cells[index];
            auto p=project(cell.x,cell.y,cell.height);
            if (ground) {
                const auto& tile=arena->map.tiles[index];
                if (ground->draw(tile.tile,tile.subtile,p.x-30,p.y-15,cell.height)) {
                    ++drawn_tiles;
                    return;
                }
            }
            bool stripe=(cell.x+cell.y)%2;
            auto fill=stripe ? rgb(0x245052) : rgb(0x204749);
            if (arena) {
                int shade=std::clamp(cell.height-arena->map.low,0,16);
                fill=cell.water ? rgb(0x2a699b) : cell.rock ? rgb(0x594c46) :
                    rgb((stripe ? 0x20474c : 0x214a50)+0x060500*shade);
            }
            c.diamond(p.x,p.y,radius-1,cell.local ? fill : rgb(0x17282e));
        };
        if (arena) {
            for (auto i : visible) draw_cell(i);
            return !visible.empty();
        }
        for (std::size_t i=0; i<state.cells.size(); ++i) draw_cell(i);
        return false;
    }
};
} // namespace ra2::simulation::production::detail
