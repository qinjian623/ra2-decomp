// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include "landscape.h"
#include "game_archive.h"
#include "../map/objects/objects.h"
#include "../map/tiles/tiles.h"
#include "input_events.h"
#include "screen.h"
#include "terrain_view.h"
#include "keyboard.h"
#include "msgloop.h"
#include "win.h"
#include "stimer.h"

extern KeyboardClass* Keyboard;

namespace ra2::game {
namespace {
using namespace ra2::pixels;
using namespace ra2::events;
constexpr int width = terrain_width, height = terrain_height;
constexpr int top = 78, bottom = height - 96;
constexpr int midx = width/2, midy = (top + bottom)/2;
constexpr unsigned grid = 512;

Color shade(int value, int scale, bool in_map, bool wall = false)
{
    // Only values stored in the map are shown. Tile art and terrain
    // passability cannot be inferred from an IsoMapPack5 tile number.
    const int intensity = !in_map ? 36 : wall ? 58 : 100;
    auto mix = [&](int lo, int hi) { return (lo + (hi-lo)*value/std::max(1, scale))*intensity/100; };
    return rgb((mix(43,192) << 16) | (mix(92,228) << 8) | mix(110,158));
}

struct Camera {
    double cx = 0, cy = 0, sx = 0, sy = 0, fit = 1, zoom = 1;
    bool raised = true, objects = true;

    explicit Camera(const Landscape& map)
    {
        int left = 2048, right = -2048, first = 2048, last = -2048;
        for (auto& t : map.tiles) {
            const int x = t.pos.x-t.pos.y, y = t.pos.x+t.pos.y;
            left = std::min(left,x);
            right = std::max(right,x);
            first = std::min(first,y-t.height);
            last = std::max(last,y);
        }
        sx = 0.5*(left+right);
        sy = 0.5*(first+last);
        fit = std::min({(width-62.0)/(right-left+3), 2.0*(bottom-top-63)/(last-first+3), 24.0});
        reset();
    }
    void reset() { cx = sx; cy = sy; zoom = fit; }
    bool same_view(const Camera& other) const
    {
        return cx == other.cx && cy == other.cy && zoom == other.zoom &&
               raised == other.raised && objects == other.objects;
    }
    void pan(double x, double y)
    {
        cx = std::clamp(cx+x, -512.0, 512.0);
        cy = std::clamp(cy+y, -127.0, 1024.0);
    }
    void scale(double ratio, int x = midx, int y = midy)
    {
        const auto value = std::clamp(zoom*ratio, fit, 60.0);
        if (value == fit) { reset(); return; }
        pan((x-midx)*(1/zoom-1/value), (y-midy)*2*(1/zoom-1/value));
        zoom = value;
    }
    MapPoint project(const MapTile& t) const
    {
        return {midx + int(std::lround((t.pos.x-t.pos.y-cx)*zoom)),
                midy + int(std::lround((t.pos.x+t.pos.y-cy-(raised ? t.height : 0))*zoom*0.5))};
    }
};

struct Atlas {
    Landscape map;
    Camera camera;
    std::vector<const MapTile*> index;
    std::vector<const MapTile*> starts;
    tiles::Renderer* tileset = nullptr;
    objects::Renderer* sprites = nullptr;
    unsigned rendered = 0, rendered_objects = 0;
    std::optional<Camera> previous;
    std::vector<Color> background;
    struct Pick { MapPoint point; const MapTile* tile; };
    std::vector<Pick> visible;
    unsigned frame = 0, remainder = 0;
    bool paused = false;

    explicit Atlas(const char* name) : map(load_landscape(name)), camera(map), index(grid*grid)
    {
        // Back to front so the lower edges of raised cells hide the slope behind them.
        std::sort(map.tiles.begin(), map.tiles.end(), [](auto& a, auto& b) {
            const int diff = a.pos.x+a.pos.y-b.pos.x-b.pos.y;
            return diff ? diff < 0 : a.pos.x < b.pos.x;
        });
        for (auto& t : map.tiles) index[t.pos.y*grid+t.pos.x] = &t;
        for (auto p : map.starts) {
            auto tile = get(p.x,p.y);
            if (!tile) throw std::runtime_error("player start has no map cell");
            starts.push_back(tile);
        }
    }

    const MapTile* get(unsigned x, unsigned y) const
    {
        return x < grid && y < grid ? index[y*grid+x] : nullptr;
    }

    bool use_art() const { return (tileset || sprites) && camera.raised && camera.zoom == 30; }
    bool animation() const { return camera.objects && use_art() && sprites && sprites->animated(); }
    bool advance(std::uint64_t elapsed_ms)
    {
        if (paused || !animation()) return false;
        auto elapsed = elapsed_ms * TICKS_PER_SECOND + remainder;
        remainder = elapsed % 1000;
        frame += unsigned(elapsed / 1000);
        return elapsed >= 1000;
    }

    void cell(Canvas c, const MapTile& tile, MapPoint p)
    {
        const bool marker = camera.objects && tile.overlay >= 0 &&
                            (!use_art() || !sprites || !sprites->has_overlay(tile));
        if (use_art() && tileset && p.x >= -90 && p.x < width+90 && p.y >= top-120 && p.y < bottom+120 &&
            tileset->draw(tile.tile, tile.subtile, p.x-30, p.y-15, tile.height)) {
            ++rendered;
            if (marker) c.box(p.x-3,p.y-3,7,7,amber);
            return;
        }
        const int radius = int(std::ceil(camera.zoom/2));
        if (p.x < -2*radius || p.x >= width+2*radius || p.y >= bottom+radius) return;
        const int x = tile.pos.x, y = tile.pos.y;
        const int range = map.high-map.low, level = tile.height - map.low;
        int drop = 0;
        if (camera.raised && level) {
            for (auto neighbour : {get(x+1,y), get(x,y+1)}) {
                const auto other = neighbour ? neighbour->height : map.low;
                drop = std::max(drop, int(std::lround((tile.height-other)*camera.zoom/2)));
            }
        }
        if (p.y + radius + drop < top) return;
        if (drop) {
            const auto edge = shade(level,range,tile.local,true);
            c.diamond(p.x,p.y+drop,radius,edge);
            c.box(p.x-2*radius,p.y,4*radius+1,drop,edge);
        }
        if (radius >= 6) c.diamond(p.x,p.y,radius,dark);
        const auto color = map.water(tile) ? rgb(0x285a92) : map.beach(tile) ? rgb(0xb7aa77) :
                           shade(level,range,tile.local);
        c.diamond(p.x,p.y,radius-(radius >= 6), color);
        if (marker) {
            const int side = std::max(1, radius/2);
            c.box(p.x-side/2,p.y-side/2,side,side,amber);
        }
    }

    // Re-rendering a large map on every animation tick would project
    // hundreds of thousands of offscreen cells. Keep the bare ground
    // until the camera or overlay visibility changes.
    void ground(Canvas c)
    {
        if (previous && camera.same_view(*previous)) {
            for (int y=top; y<bottom; ++y)
                std::copy_n(background.data()+(y-top)*width,width,c.pixels+y*c.pitch);
            return;
        }
        visible.clear();
        rendered = 0;
        if (use_art() && tileset) tileset->begin_frame();
        c.box(0,0,width,height,rgb(0x09161e));
        int margin = int(std::ceil(camera.zoom/2))*2;
        for (const auto& t : map.tiles) {
            auto p = camera.project(t);
            cell(c,t,p);
            if (p.x >= -margin && p.x < width+margin && p.y >= top-margin && p.y < bottom+margin)
                visible.push_back({p,&t});
        }
        background.resize((bottom-top)*width);
        for (int y=top; y<bottom; ++y)
            std::copy_n(c.pixels+y*c.pitch,width,background.data()+(y-top)*width);
        previous = camera;
    }

    void render(Canvas c, int mx, int my)
    {
        ground(c);
        rendered_objects = 0;
        if (camera.objects && use_art() && sprites) {
            auto origin = camera.project(MapTile{{0,0},0,0,0,false});
            rendered_objects = sprites->draw(origin.x,origin.y,frame);
        }
        const MapTile* selected = nullptr;
        if (my >= top && my < bottom) {
            int margin = int(std::ceil(camera.zoom/2))*2;
            for (auto it = visible.rbegin(); it != visible.rend(); ++it) {
                auto p = it->point;
                if (std::abs(mx-p.x) + 2*std::abs(my-p.y) > margin) continue;
                selected = it->tile;
                break;
            }
        }
        if (selected) {
            auto p = camera.project(*selected);
            int r = std::max(3, int(std::ceil(camera.zoom/2)));
            for (int i=-r; i<=r; ++i) {
                int dx = 2*(r-std::abs(i));
                c.box(p.x-dx-1,p.y+i,3,1,paper);
                c.box(p.x+dx-1,p.y+i,3,1,paper);
            }
        }
        char label[128];
        for (std::size_t i=0; i<starts.size(); ++i) {
            const auto p = camera.project(*starts[i]);
            std::snprintf(label,sizeof(label),"%u",unsigned(i+1));
            c.marker(p.x,p.y,label,amber);
        }
        c.box(0,0,width,top,dark);
        c.box(0,top-1,width,1,border);
        c.box(0,bottom,width,height-bottom,dark);
        c.box(0,bottom,width,1,border);
        c.box(28,21,5,33,cyan);
        c.label(49,19,rendered ? "TILE VIEW" : "HEIGHT MAP",paper,3);
        std::snprintf(label,sizeof(label),"%s / %d X %d",map.theater.c_str(),map.width,map.height);
        c.label(49,49,label,muted,1);
        if (map.generated) c.label(49,63,"GENERATED TERRAIN",amber,1);
        else if (!tileset) c.label(49,63,"NO TILE ART / SHOWING HEIGHTS",amber,1);
        else if (!sprites && !map.objects.empty()) c.label(49,63,"NO MATCHING OBJECT ART",amber,1);
        if (animation()) c.label(608,63,paused ? "SPACE PLAY" : "SPACE PAUSE",cyan,1);
        c.label(306,19,"CELLS",muted,1);
        std::snprintf(label,sizeof(label),"%zu",map.tiles.size());
        c.label(306,34,label,paper,3);
        c.label(449,19,"LEVELS",muted,1);
        std::snprintf(label,sizeof(label),"%d - %d",map.low,map.high);
        c.label(449,34,label,cyan,3);
        bool show_objects = use_art() && sprites;
        c.label(608,19,show_objects ? "OBJECTS DRAWN" : "OVERLAYS",muted,1);
        std::snprintf(label,sizeof(label),"%u",show_objects ? rendered_objects : unsigned(map.overlays));
        c.label(608,34,camera.objects ? label : "OFF",amber,3);
        c.label(772,19,"PLAYER STARTS",muted,1);
        std::snprintf(label,sizeof(label),"%zu",starts.size());
        c.label(772,34,label,paper,3);
        if (selected) {
            std::snprintf(label,sizeof(label),"CELL %d,%d    LEVEL %d    TILE %d / %d",
                          selected->pos.x,selected->pos.y,selected->height,selected->tile,selected->subtile);
            c.label(29,bottom+18,label,paper);
            if (selected->overlay >= 0) {
                std::snprintf(label,sizeof(label),"OVERLAY %d / %d", selected->overlay,selected->overlay_data);
                c.label(649,bottom+18,label,amber);
            }
        } else {
            c.label(29,bottom+18,"LOW",muted);
            for (int i=0; i<=42; ++i) c.box(78+i*5,bottom+19,5,12,shade(i,42,true));
            c.label(308,bottom+18,"HIGH",muted);
            c.box(425,bottom+19,12,12,amber);
            c.label(449,bottom+18,"OVERLAY",muted);
            c.label(650,bottom+18,"1-8  PLAYER START",muted);
        }
        c.box(28,bottom+48,width-56,1,border);
        c.label(29,bottom+65,"+/- ZOOM  ARROWS PAN  O OBJECTS  H RELIEF  R RESET  ESC BACK",muted);
        if (tileset || sprites)
            c.label(805,bottom+65,use_art() ? "T OVERVIEW" : tileset ? "T TILES" : "T OBJECTS",cyan);
    }

    bool command(int key)
    {
        if (key & WWKEY_RLS_BIT) return false;
        switch (key & 255) {
        case VK_HOME: case 'R': camera.reset(); return true;
        case 'O': camera.objects = !camera.objects; return true;
        case VK_SPACE:
            if (!animation()) return false;
            paused = !paused;
            return true;
        case 'H': camera.raised = !camera.raised; return true;
        case 'T':
            if (!tileset && !sprites) return false;
            if (use_art()) camera.reset();
            else {
                camera.raised = true;
                camera.zoom = 30; // Original 60 x 30 pixel tile grid.
            }
            return true;
        case VK_LEFT: camera.pan(-65/camera.zoom,0); return true;
        case VK_RIGHT: camera.pan(65/camera.zoom,0); return true;
        case VK_UP: camera.pan(0,-130/camera.zoom); return true;
        case VK_DOWN: camera.pan(0,130/camera.zoom); return true;
        case VK_ADD: case VK_OEM_PLUS: camera.scale(1.5); return true;
        case VK_SUBTRACT: case VK_OEM_MINUS: camera.scale(1/1.5); return true;
        case VK_LBUTTON: case VK_RBUTTON:
            camera.scale((key & 255) == VK_LBUTTON ? 1.5 : 1/1.5,Keyboard->MouseQX,Keyboard->MouseQY);
            return true;
        default: {
            auto i = std::size_t((key & 255) - '1');
            if (i >= starts.size()) return false;
            auto& t = *starts[i];
            camera.cx = t.pos.x-t.pos.y;
            camera.cy = t.pos.x+t.pos.y-(camera.raised ? t.height : 0);
            camera.zoom = std::max(camera.zoom,20.0);
            return true;
        }
        }
    }
};

// The regular window procedure sends the wheel to the sidebar. This view
// has no sidebar. Use the original message-loop hook for its lifetime only.
struct Wheel {
    static inline Wheel* active;
    bool (*previous)(MSG&) = Message_Intercept_Handler;
    Camera& camera;
    bool changed = false;
    static bool receive(MSG& msg)
    {
        if (msg.hwnd == MainWindow && msg.message == WM_MOUSEWHEEL) {
            POINT p = msg.pt;
            ScreenToClient(MainWindow, &p);
            active->camera.scale(SHORT(HIWORD(msg.wParam)) > 0 ? 1.25 : 0.8, p.x, p.y);
            active->changed = true;
            return true;
        }
        return active->previous && active->previous(msg);
    }
    explicit Wheel(Camera& view) : camera(view) { active = this; Message_Intercept_Handler = receive; }
    ~Wheel() { Message_Intercept_Handler = previous; active = nullptr; }
};
} // namespace

int landscape_view(const char* name, bool self_test)
try {
    Atlas atlas(name);
    Screen screen(width,height);
    if (!screen.frame()) return 1;
    Packages packages;
    std::optional<tiles::Renderer> renderer;
    std::optional<objects::Renderer> sprites;
    if (!atlas.map.generated) {
        auto custom = map_terrain(atlas.map, name);
        packages.mount_core();
        for (auto& archive : tiles::theater_archives(atlas.map.theater.c_str()))
            packages.optional(archive.c_str());
        renderer.emplace(*screen.frame(),atlas.map.theater.c_str(),std::move(custom));
        if (renderer->set_clip(0,top,width,bottom-top)) atlas.tileset = &*renderer;
        sprites.emplace(*screen.frame(),atlas.map,0,top,width,bottom-top,atlas.tileset);
        if (sprites->valid()) atlas.sprites = &*sprites;
    }
    Wheel wheel(atlas.camera);
    POINT cursor{-1,-1};
    auto draw = [&] { return screen.draw([&](Canvas c) { atlas.render(c,cursor.x,cursor.y); }); };
    std::optional<Uint64> last;
    auto refresh = [&](Uint64 now, bool dirty = false) {
        if (!GameInFocus) {
            last.reset();
            return true;
        }
        POINT pos{};
        if (GetCursorPos(&pos) && ScreenToClient(MainWindow,&pos) &&
            (pos.x != cursor.x || pos.y != cursor.y)) {
            cursor = pos;
            dirty = true;
        }
        // Redraw once on return. Keep the partial tick and the user's pause
        // setting, but do not charge background time to the animation.
        if (last) dirty |= atlas.advance(now - *last);
        else dirty = true;
        last = now;
        dirty |= wheel.changed;
        wheel.changed = false;
        return !dirty || draw();
    };
    if (!draw()) return 1;
    std::printf("ra2: height map %dx%d, %zu cells, %d overlays, %zu starts\n",
                atlas.map.width,atlas.map.height,atlas.map.tiles.size(),atlas.map.overlays,atlas.starts.size());
    if (!atlas.tileset && !atlas.map.generated) std::puts("ra2: no theater tile art, showing map heights");
    if (!atlas.sprites && !atlas.map.objects.empty())
        std::puts("ra2: no matching object art, map placements are not visible");
    if (self_test) {
        auto update = [&] {
            const auto start = SDL_GetTicks();
            while (MainWindow && SDL_GetTicks()-start < 1500) {
                if (!Keyboard->Check()) Sleep(1);
                else if (atlas.command(Keyboard->Get())) return draw();
            }
            return false;
        };
        auto& camera = atlas.camera;
        if (!push_click(MapPoint{midx,midy}) || !update() || camera.zoom <= camera.fit ||
            !push_key(SDL_SCANCODE_RIGHT) || !update() || camera.cx <= camera.sx ||
            !push_key(SDL_SCANCODE_O) || !update() || camera.objects ||
            !push_key(SDL_SCANCODE_H) || !update() || camera.raised) return 1;
        if (!atlas.starts.empty()) {
            if (!push_key(SDL_SCANCODE_1) || !update()) return 1;
            auto p = camera.project(*atlas.starts.front());
            if (p.x != midx || p.y != midy) return 1;
        }
        if (atlas.tileset || atlas.sprites) {
            if (!push_key(SDL_SCANCODE_T) || !update() || !atlas.use_art()) return 1;
            std::printf("ra2: %u tiles rendered by Draw_Tile\n", atlas.rendered);
            if (atlas.sprites) {
                if (atlas.rendered_objects || !push_key(SDL_SCANCODE_O) || !update() || !camera.objects) return 1;
                std::printf("ra2: %u map objects rendered\n", atlas.rendered_objects);
                if (atlas.animation()) {
                    auto focus = [](bool active) {
                        SDL_Event event{};
                        event.type = active ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
                        if (!SDL_PushEvent(&event)) return false;
                        Windows_Message_Handler();
                        return MainWindow && GameInFocus == active;
                    };
                    // At 15 Hz a frame takes 66 2/3 ms. Only the last millisecond
                    // in the foreground should complete the first frame.
                    if (!refresh(0) || !refresh(66) || atlas.frame || !focus(false)) return 1;
                    const auto before = ra2::window::presentations();
                    if (!refresh(1066,true) || !refresh(2066) || atlas.frame ||
                        ra2::window::presentations() != before || !focus(true)) return 1;
                    const auto restored = ra2::window::presentations();
                    if (!refresh(3066) || atlas.frame || ra2::window::presentations() == restored) return 1;
                    const auto resumed = ra2::window::presentations();
                    if (!refresh(3067) || atlas.frame != 1 || ra2::window::presentations() == resumed) return 1;
                    std::puts("ra2: map animation stays idle in background and resumes on the next tick");
                    if (!push_key(SDL_SCANCODE_SPACE) || !update() || !atlas.paused ||
                        !focus(false) || !refresh(4067) || !focus(true) || !refresh(5067) ||
                        !atlas.paused || !refresh(6067) || atlas.frame != 1) return 1;
                    if (!push_key(SDL_SCANCODE_SPACE) || !update() || atlas.paused ||
                        !refresh(7000) || atlas.frame != TICKS_PER_SECOND) return 1;
                    std::printf("ra2: map animation at %d ticks/s, pause and resume OK\n",TICKS_PER_SECOND);
                }
            }
        }
        if (!push_key(SDL_SCANCODE_R) || !update() || camera.zoom != camera.fit ||
            camera.cx != camera.sx || camera.cy != camera.sy) return 1;
        std::puts("ra2: zoom, pan, overlays, height, start and reset OK");
        return 0;
    }
    while (MainWindow) {
        bool dirty = false;
        while (MainWindow && Keyboard->Check()) {
            int key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            dirty |= atlas.command(key);
        }
        if (!MainWindow) break;
        if (!refresh(SDL_GetTicks(),dirty)) return 1;
        Sleep(GameInFocus ? 8 : 40);
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "ra2: terrain: %s\n", error.what());
    return 1;
}
} // namespace ra2::game
