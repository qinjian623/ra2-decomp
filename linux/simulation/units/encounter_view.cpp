// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "checkpoint.h"
#include "battlefield.h"
#include "../production/feedback.h"
#include "encounter_result.h"
#include "../../map/tiles/tiles.h"
#include "../../map/objects/objects.h"
#include "../../native/screen.h"
#include "../../native/input_events.h"
#include "keyboard.h"
#include "globals.h"

extern KeyboardClass* Keyboard;

namespace ra2::simulation::encounter {
namespace {
using namespace ra2::pixels;
constexpr Color orange = rgb(0xff9976);
constexpr Color shadow = rgb(0x091620);
constexpr int width = 960, height = 640;
constexpr int radius = 10;
struct Point {
    int x, y;
    bool operator==(Point other) const { return x == other.x && y == other.y; }
};
constexpr Point none{-1,-1};

struct Projection {
    int cx = 0, cy = 0, size;
    explicit Projection(const State& state, bool large) : size(large ? 15 : radius)
    {
        if (large) {
            center(state.vehicle.position);
            return;
        }
        int left = 1000, right = -1000, top = 1000, bottom = -1000;
        for (const auto& tile : state.cells) {
            left = std::min(left, tile.x - tile.y);
            right = std::max(right, tile.x - tile.y);
            top = std::min(top, tile.x + tile.y);
            bottom = std::max(bottom, tile.x + tile.y);
        }
        cx = width/2 - radius * (left + right);
        cy = 310 - radius * (top + bottom)/2;
    }
    Point project(double x, double y, double level = 0) const
    {
        return {cx + int(std::round((x-y)*size*2)), cy + int(std::round((x+y-level)*size))};
    }
    void center(Position pos)
    {
        auto p = project(pos.x,pos.y,pos.altitude);
        cx += width/2 - p.x;
        cy += 304 - p.y;
    }
    Point pick(const State& state, int x, int y) const
    {
        if (x < 0 || x >= width || y < 92 || y >= 516) return none;
        for (auto it = state.cells.rbegin(); it != state.cells.rend(); ++it) {
            const auto& tile = *it;
            if (!tile.local) continue;
            auto p = project(tile.x, tile.y, tile.height);
            if (std::abs(p.x-x) + std::abs(p.y-y)*2 <= size*2) return {tile.x,tile.y};
        }
        return none;
    }
};

// Read the art before open() installs the simulation's type tables. The
// encountered units retain their test weapons and movement rules. An existing
// map vehicle or infantry entry can supply a matching sprite for each one.
struct BattleArt {
    std::unique_ptr<tiles::Renderer> ground;
    std::unique_ptr<objects::Renderer> sprites;
    std::size_t vehicle = 0, infantry = 0;
    const char* vehicle_type = nullptr;
    const char* infantry_type = nullptr;
    unsigned scenery = 0;
    bool drew_vehicle = false, drew_infantry = false;

    BattleArt(Surface& target, const Battlefield* field)
    {
        if (!field) return;
        const auto& map = field->map;
        if (field->known) {
            ground = std::make_unique<tiles::Renderer>(target,map.theater.c_str(),field->custom);
            if (!ground->valid() || !ground->set_clip(0,92,width,424)) ground.reset();
        }
        auto first = [&](game::MapObject::Kind kind) {
            auto it = std::find_if(map.objects.begin(),map.objects.end(),
                                   [kind](const auto& o) { return o.kind == kind; });
            return std::size_t(it - map.objects.begin());
        };
        vehicle = first(game::MapObject::unit);
        infantry = first(game::MapObject::infantry);
        if (vehicle < map.objects.size()) vehicle_type = map.objects[vehicle].type.c_str();
        if (infantry < map.objects.size()) infantry_type = map.objects[infantry].type.c_str();
        sprites = std::make_unique<objects::Renderer>(target,map,0,92,width,424,ground.get());
        if (!sprites->valid()) sprites.reset();
    }

    void draw(const Projection& projection, unsigned frame)
    {
        if (sprites) {
            unsigned visible = sprites->draw(projection.cx,projection.cy,frame,false);
            scenery = std::max(scenery,visible);
        }
    }
};

bool draw_unit(Canvas canvas, const Unit& unit, const Projection& projection,
               Color color, const char* letter, objects::Renderer* sprites,
               std::size_t index, unsigned frame)
{
    auto p = projection.project(unit.position.x, unit.position.y, unit.position.altitude);
    if (!unit.health) {
        canvas.diamond(p.x,p.y,7,shadow);
        canvas.line(Point{p.x-4,p.y-4}, Point{p.x+5,p.y+5}, 1, muted);
        canvas.line(Point{p.x+4,p.y-4}, Point{p.x-5,p.y+5}, 1, muted);
        return false;
    }
    bool visible = sprites && sprites->draw_mobile(index,p.x,p.y,
        {frame, int(unit.facing*8), unit.moving, unit.walked, 0});
    if (!visible) {
        canvas.diamond(p.x,p.y,10,shadow);
        canvas.diamond(p.x,p.y,8,color);
        canvas.diamond(p.x,p.y,5,shadow);
        canvas.box(p.x-14,p.y-31,29,26,shadow);
        canvas.box(p.x-12,p.y-29,25,22,color);
        canvas.label(p.x-5,p.y-25,letter,shadow);
    }
    canvas.box(p.x-22,p.y-41,45,8,shadow);
    canvas.box(p.x-20,p.y-39,41*unit.health/unit.maximum,4,color);
    return visible;
}

void status(Canvas c, int x, Color color, const char* label, const Unit& unit)
{
    c.label(x,18,label,color);
    char hp[32];
    std::snprintf(hp,sizeof(hp),"%d/%d",unit.health,unit.maximum);
    c.label(x+156,18,hp,paper);
    c.box(x,43,240,8,border);
    c.box(x,43,240*unit.health/unit.maximum,8,color);
    c.label(x,64,unit.mission,muted,1);
    char pos[32];
    std::snprintf(pos,sizeof(pos),"CELL %d,%d",unit.x,unit.y);
    c.label(x+180,64,pos,muted,1);
}

struct Scene {
    State& state;
    net::Duel* duel;
    const Match* match;
    const int stop_key;
    char shortcut[64]{};
    Projection projection;
    const Battlefield* field;
    std::unique_ptr<tiles::TacticalView> background;
    BattleArt& art;
    production::Feedback feedback;
    Side controlled;
    bool watch_infantry = false, follow = true;
    Checkpoint checkpoint;
    bool paused = false, failed = false, drawn = false;
    Point hover = none;
    Point goal = none;
    Point saved_goal = none;
    const char* order = "READY";
    const char* notice = "EMPTY";

    Scene(State& state, Surface& target, bool self_test, int stop_key,
          net::Duel* duel, const Match* match, const Battlefield* field, BattleArt& art) :
        state(state), duel(duel), match(match), stop_key(stop_key),
        projection(state,field != nullptr), field(field), art(art),
        feedback(state.cells,art.vehicle_type,art.infantry_type),
        controlled(match && match->guest ? Side::infantry : Side::vehicle)
    {
        if (!field) {
            background = std::make_unique<tiles::TacticalView>(target,
                self_test ? nullptr : "TEMPERATE",0,92,width,424,radius);
        }
        char key[32]{};
        GetKeyNameTextA(MapVirtualKeyA(stop_key & 255, MAPVK_VK_TO_VSC) << 16, key, sizeof(key));
        std::snprintf(shortcut,sizeof(shortcut),"%s%s%s%s",stop_key & KN_CTRL_BIT ? "CTRL+" : "",
                      stop_key & KN_ALT_BIT ? "ALT+" : "",stop_key & KN_SHIFT_BIT ? "SHIFT+" : "",
                      key[0] ? key : "-");
    }

    void draw(Canvas c)
    {
        c.box(0,0,width,height,dark);
        c.box(0,92,width,425,shadow);
        if (field && follow) projection.center((watch_infantry ? state.infantry : state.vehicle).position);
        drawn = background && background->draw(projection.cx,projection.cy);
        auto* tileset = art.ground.get();
        if (tileset) tileset->begin_frame();
        const int radius = projection.size;
        for (std::size_t index = 0; index < state.cells.size(); ++index) {
            const auto& tile = state.cells[index];
            const Point cell{tile.x,tile.y};
            if (drawn && !(cell == hover) && !(cell == goal)) continue;
            auto p = projection.project(tile.x,tile.y,tile.height);
            if (p.x < -90 || p.x > width+90 || p.y < -28 || p.y > 635) continue;
            bool rendered = drawn;
            if (tileset) {
                const auto& source = field->map.tiles[index];
                rendered = tileset->draw(source.tile,source.subtile,p.x-30,p.y-15,tile.height);
            }
            const bool stripe = (tile.x+tile.y) % 2;
            auto fill = tile.local ? (stripe ? rgb(0x245052) : rgb(0x204749)) :
                                      (stripe ? rgb(0x17282e) : rgb(0x142329));
            if (field && tile.local) {
                const int level = std::clamp(tile.height - field->map.low,0,16);
                fill = tile.water ? rgb(0x2a699b) : tile.rock ? rgb(0x594c46) :
                    rgb((stripe ? 0x20474c : 0x214a50) + 0x060500 * level);
            }
            if (cell == hover) {
                c.diamond(p.x,p.y,radius,paper);
                c.diamond(p.x,p.y,radius-2,fill);
            } else if (!rendered) {
                c.diamond(p.x,p.y,radius-1,fill);
            }
            if (cell == goal && (match && match->guest ? state.infantry : state.vehicle).moving) {
                c.diamond(p.x,p.y,8,cyan);
                c.diamond(p.x,p.y,6,shadow);
                c.box(p.x-4,p.y,9,1,cyan);
                c.box(p.x,p.y-3,1,7,cyan);
            }
        }
        art.draw(projection,state.frame);
        art.drew_vehicle |= draw_unit(c,state.vehicle,projection,cyan,"V",art.sprites.get(),
                                       art.vehicle,state.frame);
        art.drew_infantry |= draw_unit(c,state.infantry,projection,orange,"I",art.sprites.get(),
                                        art.infantry,state.frame);
        for (const auto& shot : state.shots) {
            auto p = projection.project(shot.x,shot.y);
            c.diamond(p.x,p.y,2,shadow);
            p.y -= int(std::round(radius*shot.altitude)) + 6;
            c.box(p.x-3,p.y-3,7,7,shadow);
            c.box(p.x-2,p.y-2,5,5,amber);
        }
        // Clip map art and offscreen units to the tactical viewport.
        c.box(0,0,width,91,dark);
        c.box(0,517,width,height-517,dark);
        c.label(28,20,duel ? "LAN DUEL" : "ENCOUNTER",paper,3);
        c.label(29,57,field ? (field->known == int(state.cells.size()) ? "MAP / TEST UNITS" :
                "MAP / TEST GROUND AND UNITS") : !duel ? "ORIGINAL ENGINE / TEST UNITS" : match->guest ?
                "YOU CONTROL THE INFANTRY" : "YOU CONTROL THE VEHICLE",muted,1);
        c.box(221,16,1,58,border);
        status(c,248,cyan,"V / VEHICLE",state.vehicle);
        status(c,528,orange,"I / INFANTRY",state.infantry);
        c.box(798,16,1,58,border);
        const auto labels = match_labels(state.result, duel, paused);
        const int scale = std::strlen(labels.status) * 12 > width - 824 ? 1 : 2;
        c.label(824,21,labels.status,labels.banner || paused ? amber : cyan,scale);
        char label[56];
        std::snprintf(label,sizeof(label),"FRAME %d",state.frame);
        c.label(824,48,label,muted,1);
        std::snprintf(label,sizeof(label),"IN FLIGHT %zu",state.shots.size());
        c.label(824,63,label,muted,1);
        c.box(0,91,width,1,border);
        c.box(0,516,width,1,border);
        if (labels.banner) {
            c.label(28,537,labels.banner,amber);
            c.label(285,537,duel ? "ESC TO LEAVE" : "PRESS R TO START AGAIN",paper);
        } else {
            c.label(28,537,"ORDER",muted);
            c.label(108,537,order,paper);
            if (!(hover == none)) {
                std::snprintf(label,sizeof(label),"CELL %d,%d",hover.x,hover.y);
                c.label(398,537,label,muted);
            }
        }
        if (duel) {
            std::snprintf(label,sizeof(label),"ROOM  %s",match->room.c_str());
            if (std::all_of(match->room.begin(), match->room.end(), [](unsigned char ch) { return ch < 128; })) {
                c.label(616,533,label,cyan);
            } else {
                const auto translated = i18n::status(label);
                const char* title = translated.empty() ? label : translated.c_str();
                // User text needs the control font even in an English UI.
                // Without the font, show one placeholder per missing character.
                if (!i18n::draw_name(c, 616, 533, width - 616, title, cyan)) {
                    std::string fallback;
                    while (auto ch = SDL_StepUTF8(&title, nullptr))
                        fallback += ch < 128 ? char(ch) : '?';
                    c.literal(616, 533, fallback, cyan, 2);
                }
            }
            std::snprintf(label,sizeof(label),"UDP %u  /  %s",match->port,match->guest ? "JOIN" : "HOST");
        } else {
            c.label(616,533,"F5 SAVE  /  F9 LOAD",cyan);
            if (checkpoint.frame() < 0)
                std::snprintf(label,sizeof(label),"THIS WINDOW ONLY  /  %s",notice);
            else
                std::snprintf(label,sizeof(label),"THIS WINDOW ONLY  /  %s  /  FRAME %d",notice,checkpoint.frame());
        }
        c.label(616,557,label,muted,1);
        if (field) {
            c.label(28,559,"ARROWS PAN  /  TAB SWITCHES UNIT  /  HOME FOLLOWS VEHICLE",cyan,1);
            c.label(406,559,follow ? (watch_infantry ? "INFANTRY" : "VEHICLE") : "FREE CAMERA",muted,1);
        }
        auto key = [&](int x, const char* name, const char* action) {
            const auto len = int(std::strlen(name))*12 + 14;
            c.box(x,585,len,28,border);
            c.label(x+8,592,name,paper);
            c.label(x+len+9,592,action,muted);
        };
        key(28,"LMB","MOVE");
        key(166,"RMB/A","ATTACK");
        if (std::strlen(shortcut) <= 2) key(349,shortcut,"STOP");
        else {
            c.label(349,587,shortcut,cyan,1);
            c.label(349,599,"STOP",muted,1);
        }
        if (!duel) {
            key(464,"SPACE",paused ? "RESUME" : "PAUSE");
            key(650,"R","RESET");
        } else {
            c.label(464,592,match->guest ? "GUEST  /  INFANTRY" : "HOST  /  VEHICLE",
                    match->guest ? orange : cyan);
        }
        key(776,"ESC","BACK");
    }

    bool input(int key)
    {
        if (key & WWKEY_RLS_BIT) return false;
        const auto code = key & 255;
        if (field) {
            switch (code) {
            case VK_LEFT: follow = false; projection.cx = std::min(32000,projection.cx+90); return true;
            case VK_RIGHT: follow = false; projection.cx = std::max(-32000,projection.cx-90); return true;
            case VK_UP: follow = false; projection.cy = std::min(32000,projection.cy+60); return true;
            case VK_DOWN: follow = false; projection.cy = std::max(-32000,projection.cy-60); return true;
            case VK_TAB: follow = true; watch_infantry = !watch_infantry; return true;
            case VK_HOME: follow = true; watch_infantry = false; return true;
            }
        }
        if (duel && duel->phase() != net::Phase::playing) return false;
        if (!duel && code == 'R') {
            feedback.silence();
            if (!reset(state)) {
                failed = true;
                return false;
            }
            feedback.attach(state.cells);
            order = "READY";
            paused = false;
            hover = goal = none;
            return true;
        }
        if (!duel && code == VK_F5) {
            if (checkpoint.save(state)) {
                saved_goal = goal;
                notice = "SAVED";
            } else {
                notice = "SAVE FAILED";
            }
            return true;
        }
        if (!duel && code == VK_F9) {
            if (checkpoint.frame() < 0) {
                notice = "NO SAVE YET";
                return true;
            }
            feedback.silence();
            if (checkpoint.load(state)) {
                notice = "LOADED";
                goal = saved_goal;
                order = "RESTORED";
            } else {
                notice = "LOAD FAILED";
                if (!GameActive) {
                    failed = !open(state,field);
                    order = "RESET";
                    goal = none;
                }
            }
            if (!failed) feedback.attach(state.cells);
            return true;
        }
        if (state.result != Outcome::running) return false;
        switch (code) {
        case VK_SPACE: if (duel) return false; paused = !paused; return true;
        case VK_LBUTTON: {
            Point p = projection.pick(state, Keyboard->MouseQX, Keyboard->MouseQY);
            if (!(duel ? duel->move(p.x,p.y) : move(state,p.x,p.y))) return false;
            feedback.move(controlled);
            goal = p;
            order = "MOVE";
            return true;
        }
        case VK_RBUTTON: case 'A':
            if (!(duel ? duel->attack() : attack(state))) return false;
            feedback.attack(controlled);
            goal = none;
            order = "ATTACK";
            return true;
        default:
            if (!stop_key || (key & 0x7ff) != stop_key ||
                !(duel ? duel->stop() : stop(state))) return false;
            goal = none;
            order = "STOP";
            return true;
        }
    }

    bool tick()
    {
        return !paused && step(state);
    }
};

bool exercise(Scene& scene, ra2::game::Screen& screen)
{
    using namespace ra2::events;
    State& state = scene.state;
    auto draw = [&] { return screen.draw([&](Canvas c){ scene.draw(c); }) && scene.drawn; };
    auto change = [&] {
        const auto start = SDL_GetTicks();
        while (MainWindow && SDL_GetTicks() - start < 1500) {
            if (!Keyboard->Check()) Sleep(1);
            else if (scene.input(Keyboard->Get())) return draw();
        }
        return false;
    };
    if (!push_key(SDL_SCANCODE_F9) || !change() || scene.checkpoint.frame() >= 0) return false;
    if (!push_key(SDL_SCANCODE_SPACE) || !change() || scene.tick() || state.frame != 0) return false;
    if (!push_key(SDL_SCANCODE_SPACE) || !change() || scene.paused) return false;
    const auto goal = scene.projection.project(15,21);
    if (!push_click(goal) || !change()) return false;
    for (int i=0; i<200 && (state.vehicle.x!=15 || state.vehicle.y!=21 || state.vehicle.moving); ++i) {
        if (!scene.tick() || (i%20==0 && !draw())) return false;
    }
    if (state.vehicle.x!=15 || state.vehicle.y!=21 || state.vehicle.moving) return false;
    if (!push_click(goal, SDL_BUTTON_RIGHT) || !change() || !state.vehicle.targeting) return false;
    bool fired = false, responded = false;
    while (state.result == Outcome::running && state.frame < 800) {
        if (!scene.tick() || (state.frame%15==0 && !draw())) return false;
        if (!fired && !state.shots.empty()) {
            const auto frame = state.frame;
            const auto shot = state.shots.front();
            if (!push_key(SDL_SCANCODE_F5) || !change() || scene.checkpoint.frame()!=frame) return false;
            for (int i=0; i<12; ++i) if (!scene.tick()) return false;
            if (!push_key(SDL_SCANCODE_F9) || !change() || state.frame!=frame || state.shots.empty() ||
                state.shots.front().x!=shot.x || state.shots.front().y!=shot.y ||
                state.shots.front().altitude!=shot.altitude) return false;
            fired = true;
        }
        responded |= state.infantry.targeting;
    }
    if (!fired || !responded || state.result != Outcome::vehicle || !state.shots.empty() ||
        state.vehicle.health >= state.vehicle.maximum || !draw()) return false;
    std::printf("ra2: EventClass move and attack, F5/F9 restored frame %d, "
                "LogicClass combat complete after %d frames, vehicle %d HP, infantry %d HP\n",
                scene.checkpoint.frame(),state.frame,state.vehicle.health,state.infantry.health);
    if (!push_key(SDL_SCANCODE_R) || !change() || state.frame != 0 ||
        state.infantry.health != state.infantry.maximum) return false;
    if (scene.stop_key == 'J') {
        if (scene.input('S') || !push_click(goal) || !change() || !push_key(SDL_SCANCODE_J) ||
            !change() || std::strcmp(scene.order,"STOP")) return false;
        std::puts("ra2: changed StopObject shortcut J issued a vehicle STOP event");
    }
    return push_key(SDL_SCANCODE_F9) && change() &&
           state.frame == scene.checkpoint.frame() && !state.shots.empty();
}
} // namespace

int view(bool self_test, int stop_key, const Match* match, const Battlefield* field)
{
    ra2::game::Screen screen(width,height);
    State state;
    if (!screen.frame()) return 1;
    BattleArt art(*screen.frame(),field);
    net::Duel duel;
    if (match) {
        if (!duel.start(state, match->guest ? net::Role::guest : net::Role::host, match->port,
                        match->room.c_str(), field)) {
            std::fprintf(stderr,"ra2: could not start LAN game on port %u\n",match->port);
            return 1;
        }
    } else if (!open(state,field)) {
        std::fputs("ra2: could not place both test units\n",stderr);
        return 1;
    }
    struct Cleanup { bool local; ~Cleanup() { if (local) close(); } } cleanup{!match};
    Scene scene(state,*screen.frame(),self_test,stop_key,match ? &duel : nullptr,match,field,art);
    auto draw = [&] { return screen.draw([&](Canvas c){ scene.draw(c); }); };
    if (!draw()) return 1;
    if (self_test && field && !match) {
        const auto& map = field->map;
        if (state.cells.size() != map.tiles.size() || state.vehicle.x != map.starts[0].x ||
            state.vehicle.y != map.starts[0].y || state.infantry.x != map.starts[1].x ||
            state.infantry.y != map.starts[1].y) return 1;
        for (std::size_t i=0; i<state.cells.size(); ++i) {
            const auto& cell = state.cells[i];
            const auto& src = map.tiles[i];
            if (cell.x != src.pos.x || cell.y != src.pos.y || cell.height != src.height ||
                cell.local != src.local) return 1;
        }
        if (!scene.input(VK_RIGHT) || scene.follow || !draw() || !scene.input(VK_TAB) ||
            !scene.watch_infantry || !draw() || !scene.input(VK_HOME) || !draw()) return 1;
        if (!scene.input('A')) return 1;
        for (int i=0; i<90 && state.result == Outcome::running; ++i)
            if (!scene.tick()) return 1;
        if (!draw()) return 1;
        if (art.sprites)
            std::printf("ra2: encounter art: %u scenery, %d vehicle, %d infantry\n",
                        art.scenery,art.drew_vehicle,art.drew_infantry);
        std::printf("ra2: MapClass battle %zu cells, vehicle (%d,%d) vs infantry (%d,%d), %d ticks\n",
                    state.cells.size(),map.starts[0].x,map.starts[0].y,map.starts[1].x,map.starts[1].y,state.frame);
        return 0;
    }
    if (self_test && !match) return exercise(scene,screen) ? 0 : 1;
    const auto start = SDL_GetTicks();
    auto next = start;
    bool attacking = false;
    if (match) {
        std::printf("ra2: %s %s on UDP %u\n",duel.status(),match->room.c_str(),match->port);
        std::fflush(stdout);
    }
    while (MainWindow) {
        scene.feedback.poll();
        bool dirty = false;
        while (MainWindow && Keyboard->Check()) {
            int key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            dirty |= scene.input(key);
            if (scene.failed) return 1;
        }
        if (!MainWindow) break;
        auto now = SDL_GetTicks();
        if (match) {
            const bool advance = now >= next;
            dirty |= duel.poll(advance);
            if (advance) next = now + (self_test ? 1 : 33);
            if (self_test) {
                if (duel.phase() == net::Phase::playing && !attacking) {
                    if (!events::push_key(SDL_SCANCODE_A)) return 1;
                    attacking = true;
                }
                if (duel.phase() == net::Phase::finished) {
                    std::printf("ra2: LAN finished frame %d, HP %d/%d\n",state.frame,
                                state.vehicle.health,state.infantry.health);
                    return attacking && state.result != Outcome::running && draw() ? 0 : 1;
                }
                if (now - start > 20000 || duel.phase() > net::Phase::finished) {
                    std::fprintf(stderr,"ra2: LAN %s frame %d\n",duel.status(),state.frame);
                    return 1;
                }
            }
        } else if (GameInFocus && now >= next) {
            dirty |= scene.tick();
            next = now + 33;
        }
        POINT mouse{};
        if (GetCursorPos(&mouse)) {
            auto hover = scene.projection.pick(state,mouse.x,mouse.y);
            dirty |= !(hover == scene.hover);
            scene.hover = hover;
        }
        if (dirty && (!self_test || state.frame % 15 == 0) && !draw()) return 1;
        Sleep(self_test ? 1 : 8);
    }
    return 0;
}
} // namespace ra2::simulation::encounter
