// SPDX-License-Identifier: GPL-3.0-or-later
#include "minimap.h"
#include "lan_diplomacy.h"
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
#include "scenario.h"
#include "detected.hh"
#include "beacon.h"

extern BeaconManagerClass BeaconManager;

namespace ra2::game {
namespace {
using namespace pixels;
constexpr Color unknown = rgb(0x06131b), enemy = rgb(0xff7669);
constexpr Color neutral = rgb(0xc4bdde), ally = rgb(0x79e367);
constexpr Color levels[] = {
    rgb(0x245658), rgb(0x2d615b), rgb(0x376c5d), rgb(0x437760),
    rgb(0x538563), rgb(0x639267), rgb(0x749d6c), rgb(0x86a572),
    rgb(0x98ad79), rgb(0xabb580), rgb(0xbbbc89), rgb(0xcac392),
    rgb(0xd4cb9e), rgb(0xddd4b0), rgb(0xe6e1c8), rgb(0xf3efdc)
};
bool contains(const SDL_Rect& r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}
} // namespace

void Minimap::reset()
{
    pending = dragging = eat_left = eat_right = false;
    last_frame = -1;
    image = {};
}

void Minimap::sidebar(bool enabled)
{
    // Leave the tab row and all original construction buttons reachable.
    embedded = enabled;
    toggle.y = embedded ? top() : 1;
    reset();
}

void Minimap::show(bool value)
{
    reset();
    open = value;
}

int Minimap::left() { return VisibleRect.Width - 168; }

bool Minimap::receive(const MSG& msg)
{
    if ((msg.message == WM_KEYDOWN || msg.message == WM_KEYUP) && msg.wParam == 'M') {
        if (msg.message == WM_KEYDOWN && !(msg.lParam & (1u << 30))) show(!open);
        return true;
    }
    if (msg.message == WM_CANCELMODE || msg.message == WM_KILLFOCUS) {
        dragging = eat_left = eat_right = false;
        return false;
    }
    if (msg.message == WM_LBUTTONUP && eat_left) { dragging = eat_left = false; return true; }
    if (msg.message == WM_RBUTTONUP && eat_right) { eat_right = false; return true; }
    const bool right = msg.message == WM_RBUTTONDOWN || msg.message == WM_RBUTTONDBLCLK;
    const bool left_down = msg.message == WM_LBUTTONDOWN || msg.message == WM_LBUTTONDBLCLK;
    const bool motion = msg.message == WM_MOUSEMOVE;
    if (!right && !motion && !left_down) return false;
    const int x = short(LOWORD(msg.lParam)) - left(), y = short(HIWORD(msg.lParam));
    if (motion && !dragging) return false;
    if (!motion && contains(toggle, x, y)) {
        if (msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN) show(!open);
    } else if (open && (dragging || (x >= 0 && y >= top() && (!embedded || y < 156)))) {
        if (right) show(false);
        else if (image.w && (dragging || contains(image, x, y))) {
            dragging = pending = true;
            // Pick the middle of the clicked pixel, including at a scaled
            // window size. The engine clamps the resulting camera center.
            int dx = std::clamp(x - image.x, 0, image.w - 1);
            int dy = std::clamp(y - image.y, 0, image.h - 1);
            target = {world.x + (2*dx + 1) * world.w / (2*image.w),
                      world.y + (2*dy + 1) * world.h / (2*image.h)};
        }
    } else return false;
    if (!motion) (right ? eat_right : eat_left) = true;
    return true;
}

bool Minimap::move_camera()
{
    if (!pending || !TacticalMap) return false;
    pending = false;
    TacticalMap->Set_Tactical_Position(Point2D(target.x, target.y));
    return true;
}

SDL_Point Minimap::project(int x, int y) const
{
    return {image.x + (x - world.x) * image.w / world.w, image.y + (y - world.y) * image.h / world.h};
}

void Minimap::terrain()
{
    // Clamp two distant centers to obtain the actual scroll extent (the
    // engine includes a few rows beyond the local play area).
    Point2D lo(-100000, -100000), hi(100000, 100000);
    TacticalMap->Clamp_To_Tactical_Rect(lo);
    TacticalMap->Clamp_To_Tactical_Rect(hi);
    world = {lo.X - TacticalRect.Width / 2, lo.Y - TacticalRect.Height / 2,
             hi.X - lo.X + TacticalRect.Width, hi.Y - lo.Y + TacticalRect.Height};
    if (world.w <= 0 || world.h <= 0) { image = {}; return; }
    image.w = std::clamp(height * world.w / world.h, 1, width);
    image.h = std::clamp(width * world.h / world.w, 1, height);
    image.x = (168 - image.w) / 2;
    image.y = top() + 18 + (height - image.h) / 2;
    ground.fill(0);
    int low = 16, high = -1;
    Canvas tile{ground.data(), width, image.w, image.h};
    // The global Map iterator can already be in use by the game loop.
    // Walk the alternating rows in PlayRect without changing that iterator.
    for (int v = 1; v <= 2*Map.PlayRect.Height; ++v) {
        for (int u = 0; u < Map.PlayRect.Width; ++u) {
            const Cell pos = Map.PlayRect_To_Cell(Cell(u, v));
            if (!Map.In_Radar(pos) || !Map.Is_Valid(pos)) continue;
            const auto& cell = Map[pos];
            const auto coord = cell.Cell_Coord();
            if (Map.Is_Shrouded(coord)) continue;
            const auto p = TacticalMap->Coord_To_Pixel_Absolute(coord);
            const auto a = project(p.X - 30, p.Y - 15);
            const auto b = project(p.X + 30, p.Y + 15);
            if (b.x <= image.x || b.y <= image.y || a.x >= image.x + image.w || a.y >= image.y + image.h) continue;
            const int level = std::clamp<int>(cell.Height, 0, 15);
            low = std::min(low, level);
            high = std::max(high, level);
            const bool fog = Scen->Special.IsFogOfWar && Map.Is_Fogged(coord);
            int sample = cell.Land == LAND_WATER ? 17 : cell.Land == LAND_ROCK ? 18 : level + 1;
            // Don't reveal mining activity in areas outside the player's sight.
            if (cell.IsBridgeTraversable ||
                (cell.Overlay >= OVERLAY_LOWBRIDGE_01 && cell.Overlay <= OVERLAY_LOWBRIDGE_26)) sample = 21;
            if (!fog && cell.Land == LAND_TIBERIUM && cell.OverlayData)
                sample = cell.Tiberium_Type_Here() == 0 ? 19 : 20;
            if (!fog && (cell.Overlay == OVERLAY_WOOD_CRATE || cell.Overlay == OVERLAY_WATER_CRATE ||
                         cell.Overlay == OVERLAY_STEEL_CRATE)) sample = 22;
            tile.box(a.x - image.x, a.y - image.y, std::max(1, b.x-a.x), std::max(1, b.y-a.y), sample + 32*fog);
        }
    }
    // Stretch the visible height range. A one-level step on a plateau
    // should remain legible at the panel's small size.
    for (auto& sample : ground) {
        if (!sample) { sample = unknown; continue; }
        const bool fog = sample > 32;
        int level = (sample & 31)-1;
        if (level < 16 && high > low) level = 2 + (level-low)*10 / (high-low);
        auto color = level == 16 ? pixels::rgb(0x26658c) :
                     level == 17 ? pixels::rgb(0x706865) :
                     level == 18 ? pixels::rgb(0xf5cc68) :
                     level == 19 ? pixels::rgb(0x46e9cc) :
                     level == 20 ? pixels::rgb(0xc9ac86) :
                     level == 21 ? pixels::rgb(0xff91da) : levels[level];
        sample = fog ? (color & 0xf7de) >> 1 : color;
    }
    last_frame = Frame;
}

void Minimap::draw(pixels::Canvas c, const char* status)
{
    using namespace pixels;
    c.box(toggle.x, toggle.y, toggle.w, toggle.h, open ? cyan : border);
    c.label(toggle.x + 6, toggle.y + 4, open ? "M HIDE" : "M MAP", open ? dark : paper, 1);
    if (!open || !TacticalMap || !PlayerPtr || !Scen) return;
    if (last_frame < 0 || Frame < last_frame || Frame - last_frame >= 5) terrain();
    if (!image.w) return;
    if (embedded) {
        c.box(0, top()+16, c.width, 94, dark);
    } else {
        c.box(1, top(), c.width-1, c.height-top(), dark);
        c.box(14, 481, 5, 5, cyan);
        c.label(25, 480, "YOUR UNITS", cyan, 1);
        c.box(101, 481, 5, 5, enemy);
        c.label(112, 480, "ENEMY", enemy, 1);
    }
    c.box(image.x-1, image.y-1, image.w+2, image.h+2, border);
    for (int row = 0; row < image.h; ++row)
        std::copy_n(ground.data()+row*width, image.w, c.pixels+(image.y+row)*c.pitch+image.x);
    const auto center = TacticalMap->Get_Tactical_Position();
    auto a = project(center.X - TacticalRect.Width/2, center.Y - TacticalRect.Height/2);
    auto b = project(center.X + TacticalRect.Width/2, center.Y + TacticalRect.Height/2);
    const int w = std::clamp(b.x - a.x, 1, image.w);
    const int h = std::clamp(b.y - a.y, 1, image.h);
    a.x = std::clamp(a.x, image.x, image.x + image.w - w);
    a.y = std::clamp(a.y, image.y, image.y + image.h - h);
    for (int d : {1, 0}) {
        const auto ink = d ? dark : paper;
        c.box(a.x-d, a.y-d, w+2*d, 1, ink);
        c.box(a.x-d, a.y+h-1+d, w+2*d, 1, ink);
        c.box(a.x-d, a.y-d, 1, h+2*d, ink);
        c.box(a.x+w-1+d, a.y-d, 1, h+2*d, ink);
    }
    for (int i = 0; i < Technos.Count(); ++i) {
        auto* object = Technos[i];
        if (!object->House || !object->IsActive || object->IsInLimbo || object->Strength <= 0) continue;
        const bool own = object->House == PlayerPtr;
        auto coord = object->Center_Coord();
        // A change in flight altitude must not move the marker across the ground.
        if (object->Fetch_RTTI() == RTTI_AIRCRAFT) coord.Z = Map.Get_Height_GL(coord);
        if (!own) {
            DetectedType detected = DETECTED_NONE;
            if (!object->IsDiscoveredByPlayer || Map.Is_Shrouded(coord) ||
                (Scen->Special.IsFogOfWar && Map.Is_Fogged(coord)) ||
                !object->Is_Radar_Visible(detected)) continue;
        }
        const auto p = TacticalMap->Coord_To_Pixel_Absolute(coord);
        const auto dot = project(p.X, p.Y);
        if (!contains(image, dot.x, dot.y)) continue;
        const bool building = object->Fetch_RTTI() == RTTI_BUILDING;
        const int r = building ? 2 : 1;
        // Use the current owner so garrisoning or capturing a building recolors it immediately.
        Color ink = enemy;
        if (own) ink = cyan;
        else if (building && object->House->Class->IsMultiplayPassive) ink = neutral;
        else if (allied_with_player(object->House)) ink = ally;
        c.box(dot.x-r-1, dot.y-r-1, 2*r+3, 2*r+3, dark);
        c.box(dot.x-r, dot.y-r, 2*r+1, 2*r+1, ink);
    }
    for (auto& group : BeaconManager.Beacons) {
        for (auto* beacon : group) {
            if (!beacon || !beacon->VisibleToPlayer()) continue;
            const auto p = TacticalMap->Coord_To_Pixel_Absolute(beacon->BeaconCoord);
            const auto dot = project(p.X, p.Y);
            if (!contains(image, dot.x, dot.y)) continue;
            for (int dy = -4; dy <= 4; ++dy) {
                const int dx = 4 - std::abs(dy);
                for (const int x : {dot.x - dx, dot.x + dx})
                    if (contains(image, x, dot.y + dy)) c.box(x, dot.y + dy, 1, 1, amber);
            }
        }
    }
    if (!embedded)
        c.label(12, 586, status ? status : "CLICK TO MOVE CAMERA", status ? amber : muted, 1);
}
} // namespace ra2::game
