// SPDX-License-Identifier: GPL-3.0-or-later
#include "layout.h"
#include "../units/encounter.h"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "rules.h"

namespace ra2::simulation::production {
namespace {
using Point=game::MapPoint;

int level(int x, int y)
{
    if (x<0 || x>=MAP_CELL_W || y<0 || y>=MAP_CELL_H) return -1;
    const Cell position(x,y);
    if (!Map.Is_Valid(position) || !Map.In_Local_Radar(position,true)) return -1;
    const auto& cell=Map[position];
    if (cell.Ramp || cell.Land<LAND_FIRST || cell.Land>=LAND_COUNT ||
        cell.Land==LAND_WATER || cell.Land==LAND_ROCK || cell.Land==LAND_WALL ||
        cell.Land==LAND_TIBERIUM || !Ground[cell.Land].Build ||
        !Ground[cell.Land].Cost[SPEED_FOOT] || !Ground[cell.Land].Cost[SPEED_TRACK]) return -1;
    return cell.Height;
}

int distance(Point a, Point b)
{
    const int x=a.x-b.x, y=a.y-b.y;
    return x*x+y*y;
}

struct Plot { Point p; int width, height; };

struct Sites {
    std::vector<Point> places;
    std::vector<Plot> occupied;

    bool fits(Point p, int w, int h, bool exit=false) const
    {
        for (const auto& taken : occupied)
            if (p.x<taken.p.x+taken.width && taken.p.x<p.x+w+exit &&
                p.y<taken.p.y+taken.height && taken.p.y<p.y+h) return false;
        return flat_site(p.x,p.y,w,h,exit);
    }

    // Prefer a nearby flat yard with space for both production buildings.
    // The small built-in maps can have very little room close to an edge.
    bool yard(Point start, Point& result, const Point* other=nullptr)
    {
        auto ordered=places;
        std::stable_sort(ordered.begin(),ordered.end(),[&](Point a,Point b) {
            return distance(a,start)<distance(b,start);
        });
        int best=-1;
        for (auto p : ordered) {
            if (best>=0 && distance(p,start)>16*16) break;
            if (other && distance(*other,p)<8*8) continue;
            if (!fits(p,2,2)) continue;
            int score=0;
            for (const auto& delta : {Point{-3,1},Point{0,-3},Point{0,3},Point{3,0}})
                if (fits({p.x+delta.x,p.y+delta.y},2,2)) { score+=1; break; }
            for (const auto& delta : {Point{3,-1},Point{-1,3},Point{-6,-1},Point{-1,-4}})
                if (fits({p.x+delta.x,p.y+delta.y},5,3,true)) { score+=2; break; }
            if (score>best) {
                best=score;
                result=p;
                if (best==3) break;
            }
        }
        if (best<0) return false;
        occupied.push_back({result,2,2});
        return true;
    }

    bool nearest(Point start, Point& result, int w=1, int h=1)
    {
        int best=std::numeric_limits<int>::max();
        for (const auto p : places) {
            int d=distance(p,start);
            if (d>=best || !fits(p,w,h)) continue;
            best=d;
            result=p;
        }
        if (best==std::numeric_limits<int>::max()) return false;
        occupied.push_back({result,w,h});
        return true;
    }
};
} // namespace

bool flat_site(int x, int y, int width, int height, bool exit)
{
    int ground=level(x,y);
    if (ground<0) return false;
    for (int i=0; i<width; ++i)
        for (int j=0; j<height; ++j)
            if (level(x+i,y+j)!=ground) return false;
    return !exit || level(x+width,y+1)==ground;
}

bool plan(Layout& layout, const encounter::Battlefield& field)
{
    const auto& map=field.map;
    if (map.starts.empty()) return false;
    Sites sites;
    for (const auto& tile : map.tiles)
        if (level(tile.pos.x,tile.pos.y)>=0) sites.places.push_back(tile.pos);
    layout.map_id=encounter::terrain_id(field);
    if (!sites.yard(map.starts.front(),layout.home)) return false;
    layout.two_bases=false;
    for (std::size_t i=1; i<map.starts.size(); ++i) {
        if (sites.yard(map.starts[i],layout.away,&layout.home)) {
            layout.two_bases=true;
            break;
        }
    }
    auto home=layout.home;
    if (layout.two_bases && (!sites.nearest({home.x+2,home.y-1},layout.vehicle) ||
                             !sites.nearest({home.x+2,home.y+3},layout.infantry))) {
        layout.two_bases=false;
        sites.occupied.resize(1);
    }
    // Keep the original amount of ore. On tight maps fall back to separate
    // cells when no intact three-by-two rectangle is available.
    const Point deposit{home.x+7,home.y+5};
    Point corner;
    if (sites.nearest(deposit,corner,3,2)) {
        for (int i=0; i<6; ++i) layout.ore[i]={corner.x+i%3,corner.y+i/3};
    } else {
        for (auto& p : layout.ore)
            if (!sites.nearest(deposit,p)) return false;
    }
    return true;
}
} // namespace ra2::simulation::production
