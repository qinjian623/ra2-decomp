// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "game_save.h"
#include "feedback.h"
#include "map_camera.h"
#include "../../native/screen.h"
#include "../../native/input_events.h"
#include "keyboard.h"

extern KeyboardClass* Keyboard;

namespace ra2::simulation::production {
namespace {
using namespace ra2::pixels;
constexpr int width = 960, height = 640;
constexpr int card_y = 118, spacing = 65, card_height = 59;
constexpr Color sky = rgb(0x89c7ff), shadow = rgb(0x091620), red = rgb(0xff987d);
constexpr const char* names[] = {"BARRACKS","WORKSHOP","INFANTRY","VEHICLE","REFINERY","POWER","MINER","YARD"};
constexpr const char* markers[] = {"B","W","I","V","R","P","H","Y"};
constexpr Color colors[] = {cyan,sky,cyan,sky,amber,sky,amber,amber};

using detail::Camera;
using detail::Point;
using detail::none;
using detail::field_width;
using detail::top;
using detail::bottom;

struct Scene {
    State& state;
    ra2::game::Screen& screen;
    Camera camera;
    const int radius;
    Feedback feedback;
    struct View { int cx=0, cy=0, follow=-1; } views[2];
    Item focus = Item::barracks;
    std::vector<int> selected;
    Point anchor = none, drag = none;
    bool shift = false, extend = false;
    Point hover = none;
    bool paused = false, failed = false, drawn = false;
    const char* notice = "";
    Checkpoint slots[2];
    Replay recording, saved_orders[2];
    const char* disk_status = "";

    bool battle() const { return state.result!=Outcome::training; }
    Checkpoint& checkpoint() { return slots[battle() ? 1 : 0]; }

    Replay& saved_recording() { return saved_orders[battle() ? 1 : 0]; }

    void instructions()
    {
        selected.clear();
        if (!failed) camera.base(state,false);
        anchor = drag = none;
        focus = Item::barracks;
        paused = false;
        disk_status = "";
        hover = none;
        notice = battle() ? "DESTROY THE RED YARD AND PROTECT YOURS" :
                            "SELECT THE YARD AND PRESS E TO REPAIR";
    }

    Scene(State& state, ra2::game::Screen& screen, bool self_test, Camera&& next) :
        state(state), screen(screen), camera(std::move(next)), radius(camera.radius), feedback(state.cells)
    {
        camera.init(*screen.frame(),state,self_test);
        instructions();
    }

    Point project(double x, double y) const { return camera.project(x,y); }
    Point pick(int x, int y) const { return camera.pick(state,x,y); }

    void follow()
    {
        if (camera.follow<0) return;
        if (const auto* a=lookup(camera.follow)) camera.center(state,camera.project(*a));
        else camera.follow=-1;
    }

    bool scroll(int code)
    {
        if (!camera.arena) return false;
        int dx=0,dy=0;
        switch (code) {
        case VK_LEFT: dx=90; break;
        case VK_RIGHT: dx=-90; break;
        case VK_UP: dy=60; break;
        case VK_DOWN: dy=-60; break;
        case VK_HOME: camera.base(state,false); return true;
        case VK_END: camera.base(state,true); return true;
        case VK_TAB: {
            auto* unit=selection();
            if (!unit || unit->width>1) {
                unit=nullptr;
                for (const auto& a : state.actors)
                    if (!a.enemy && a.width==1 && a.health>0) { unit=&a; break; }
            }
            if (!unit) camera.base(state,false);
            else {
                camera.follow=unit->id;
                follow();
            }
            return true;
        }
        default: return false;
        }
        camera.follow=-1;
        camera.pan(state,dx,dy);
        return true;
    }

    void footprint(Canvas c, double x, double y, int w, int h, Color color) const
    {
        for (int i=0; i<w; ++i) {
            for (int j=0; j<h; ++j) {
                auto p = project(x+i,y+j);
                c.diamond(p.x,p.y,radius,color);
                c.diamond(p.x,p.y,radius-1,shadow);
            }
        }
    }

    void field(Canvas c)
    {
        drawn=camera.draw(c,state);
        for (const auto& ore : state.deposits) {
            const auto p = project(ore.x,ore.y);
            if (!camera.on_screen(p,2*radius)) continue;
            c.diamond(p.x,p.y,radius-1,rgb(0x80512e));
            if (ore.amount) c.diamond(p.x,p.y,1+ore.amount/2,amber);
        }
        for (const auto& a : state.actors) {
            auto color = a.enemy ? red : colors[int(a.item)];
            auto p=camera.project(a);
            if (!camera.on_screen(p,144)) continue;
            if (a.width>1) {
                if (a.selling) color = red;
                footprint(c,a.x,a.y,a.width,a.height,contains(a.id) ? paper : color);
                c.box(p.x-12,p.y-20,25,22,contains(a.id) ? paper : shadow);
                c.box(p.x-10,p.y-18,21,18,color);
                c.label(p.x-5,p.y-16,markers[int(a.item)],shadow);
                c.box(p.x-14,p.y-27,29,6,shadow);
                c.box(p.x-12,p.y-25,25*a.health/a.maximum,2,a.repairing ? paper : color);
            } else {
                if (contains(a.id)) c.diamond(p.x,p.y,radius+2,paper);
                c.diamond(p.x,p.y,radius,shadow);
                c.diamond(p.x,p.y,radius-1,color);
                c.label(p.x-2,p.y-3,markers[int(a.item)],shadow,1);
                if (a.group) {
                    char group[] = {char('0'+a.group),0};
                    c.box(p.x+8,p.y-6,9,11,shadow);
                    c.label(p.x+10,p.y-4,group,amber,1);
                }
                if (a.item==Item::harvester && a.cargo) {
                    c.box(p.x-9,p.y-13,18,5,shadow);
                    c.box(p.x-8,p.y-12,a.cargo*4,3,amber);
                } else if (battle()) {
                    c.box(p.x-11,p.y-14,22,5,shadow);
                    c.box(p.x-10,p.y-13,20*a.health/a.maximum,3,color);
                }
            }
        }
        for (const auto& shot : state.shots) {
            auto p=project(shot.x,shot.y);
            c.diamond(p.x,p.y,2,shadow);
            p=camera.project(shot.x,shot.y,shot.altitude);
            c.diamond(p.x,p.y,3,amber);
            c.diamond(p.x,p.y,2,paper);
        }
        if (!(anchor==none) && !(anchor==drag) && !state.finished()) {
            int x=std::min(anchor.x,drag.x), y=std::min(anchor.y,drag.y);
            int w=std::abs(anchor.x-drag.x), h=std::abs(anchor.y-drag.y);
            Color line=extend ? amber : cyan;
            c.box(x,y,w+1,1,line);
            c.box(x,y+h,w+1,1,line);
            c.box(x,y,1,h+1,line);
            c.box(x+w,y,1,h+1,line);
            return;
        }
        if (hover==none || state.finished()) return;
        if (state.ready!=Item::none) {
            const auto& o = state.offers[int(state.ready)];
            footprint(c,hover.x,hover.y,o.width,o.height,can_place(hover.x,hover.y) ? cyan : red);
        } else {
            auto p=project(hover.x,hover.y);
            c.diamond(p.x,p.y,3,paper);
        }
    }

    void card(Canvas c, int i) const
    {
        auto& o=state.offers[i];
        auto item=Item(i);
        int x=field_width+16, y=card_y+i*spacing;
        Color color = o.phase==Phase::locked ? muted : colors[i];
        c.box(x,y,224,card_height,focus==item ? paper : border);
        c.box(x+2,y+2,220,card_height-4,dark);
        c.box(x+12,y+6,24,24,color);
        char label[64];
        std::snprintf(label,sizeof(label),"%d",i+1);
        c.label(x+19,y+11,label,shadow);
        c.label(x+46,y+11,names[i],color);
        std::snprintf(label,sizeof(label),"%d",o.cost);
        c.label(x+184,y+15,label,muted,1);
        const char* status = "";
        switch (o.phase) {
        case Phase::available: status = item==Item::infantry ? "TRAIN" : "BUILD"; break;
        case Phase::placed: status = "ON MAP"; break;
        case Phase::locked: status = item==Item::infantry ? "NEEDS BARRACKS" :
                                     item==Item::vehicle ? "NEEDS WORKSHOP" : "YARD BUSY"; break;
        case Phase::working: status = "IN PRODUCTION"; break;
        case Phase::funds: status = "WAITING FOR CREDITS"; break;
        case Phase::paused: status = "ON HOLD"; break;
        case Phase::ready: status = state.ready==item ? "CLICK A TILE TO PLACE" : "WAITING FOR EXIT"; break;
        }
        c.label(x+12,y+34,status,o.phase==Phase::ready || o.phase==Phase::paused ? amber : muted,1);
        if (o.count) {
            std::snprintf(label,sizeof(label),"%d / %d PCT",o.count,o.percent);
            c.label(x+141,y+34,label,paper,1);
        }
        c.box(x+12,y+47,200,4,border);
        c.box(x+12,y+47,o.phase==Phase::placed ? 200 : o.percent*2,4,color);
    }

    void draw(Canvas c)
    {
        c.box(0,0,width,height,dark);
        c.box(0,top,field_width,bottom-top,shadow);
        prune();
        follow();
        field(c);
        if (camera.arena) {
            c.box(0,0,width,top,dark);
            c.box(0,bottom,width,height-bottom,dark);
            c.box(field_width,top,width-field_width,bottom-top,dark);
        }
        c.box(0,top-1,width,1,border);
        c.box(0,bottom,width,1,border);
        c.box(field_width,top,1,bottom-top,border);
        c.label(24,19,battle() ? "SKIRMISH" : "PRODUCTION",paper,3);
        if (camera.arena) {
            c.label(25,53,camera.arena->known==int(state.cells.size()) ?
                "MAP / TEST RULES" : "MAP / TEST GROUND AND RULES",muted,1);
            c.label(25,69,"ARROWS PAN  HOME/END  TAB FOLLOW",cyan,1);
        } else c.label(25,57,"ORIGINAL ENGINE / TEST RULES",muted,1);
        char label[80];
        auto stat=[&](int x, const char* name, Color color, const char* format, auto... values) {
            c.label(x,24,name,muted,1);
            std::snprintf(label,sizeof(label),format,values...);
            c.label(x,43,label,color);
        };
        stat(228,"CREDITS",amber,"%d",state.credits);
        const bool low = state.supply < state.drain;
        stat(342,low ? "LOW POWER" : "POWER USED / MAX",low ? red : cyan,"%d / %d",state.drain,state.supply);
        int troops=0, vehicles=0, miners=0, home=0, enemy=0;
        for (const auto& a : state.actors) {
            if (a.item==Item::yard) (a.enemy ? enemy : home)=a.health;
            if (a.enemy) continue;
            troops += a.item == Item::infantry;
            vehicles += a.item == Item::vehicle;
            miners += a.item == Item::harvester;
        }
        if (battle()) {
            stat(500,"YOUR YARD",amber,"%d",home);
            stat(591,"ENEMY YARD",red,"%d",enemy);
        } else {
            stat(500,"ORE LEFT",amber,"%d",state.ore);
            stat(591,"CARGO",amber,"%d",state.cargo);
        }
        stat(728,paused ? "PAUSED" : "UNITS ON MAP",paused ? amber : paper,
             "I %d   V %d   H %d",troops,vehicles,miners);
        c.label(722,100,"ORDERS    /    QTY AND PROGRESS",muted,1);
        for (int i=0; i<int(state.offers.size()); ++i) card(c,i);
        if (checkpoint().frame()>=0) {
            std::snprintf(label,sizeof(label),"F5/F9 QUICK    %d",checkpoint().frame());
            c.label(373,606,label,amber,1);
        } else if (!state.finished()) {
            c.label(373,606,"F5/F9 QUICK SAVE/LOAD",muted,1);
        }
        c.label(531,606,state.finished() ? "F10 LOAD DISK" : "F6 SAVE DISK   F10 LOAD DISK",cyan,1);
        c.label(373,623,disk_status,amber,1);
        if (state.finished()) {
            const bool victory=state.result==Outcome::victory;
            c.label(24,538,victory ? "VICTORY / RED YARD DESTROYED" :
                    state.result==Outcome::defeat ? "DEFEAT / YOUR YARD WAS DESTROYED" : "DRAW",
                    victory ? cyan : red);
            std::snprintf(label,sizeof(label),"FRAME %d    ENEMY SQUADS %d    R NEW GAME    F2 PRODUCTION    ESC BACK",
                          state.frame,state.squads);
            c.label(24,570,label,paper,1);
            return;
        }
        if (state.ready!=Item::none) {
            std::snprintf(label,sizeof(label),"PLACE %s NEAR YOUR BUILDINGS",names[int(state.ready)]);
            c.label(24,538,label,amber);
            c.label(24,564,"GREEN TILES ARE CLEAR. RED TILES ARE BLOCKED OR TOO FAR AWAY.",muted,1);
        } else {
            c.label(24,538,notice,paper);
            c.label(24,564,battle() ?
                    "SELECT A UNIT, THEN CLICK A TARGET OR TILE.  A ATTACK YARD    G AREA GUARD    S STOP" :
                    "CLICK A UNIT THEN A TILE TO MOVE. SELECT A BUILDING FOR REPAIR OR SALE.",muted,1);
        }
        c.label(24,587,"1-6 ORDER    P HOLD OR RESUME    C CANCEL    E REPAIR    X SELL    H MINE",paper,1);
        c.label(24,606,paused ? "SPACE RESUME    R RESET    ESC BACK" :
                             "SPACE PAUSE     R RESET    ESC BACK",muted,1);
        c.label(256,606,battle() ? "F2 PRODUCTION" : "F2 SKIRMISH",cyan,1);
        c.label(488,587,"DRAG SELECT   SHIFT ADD/REMOVE",muted,1);
        c.label(24,623,"CTRL+1-6 SET GROUP    ALT+1-6 RECALL",cyan,1);
        if (selected.size()>1) {
            int hp=0, maximum=0;
            for (const auto& actor : state.actors) {
                if (!contains(actor.id)) continue;
                hp+=actor.health;
                maximum+=actor.maximum;
            }
            std::snprintf(label,sizeof(label),"%zu SELECTED",selected.size());
            c.label(722,538,label,cyan);
            std::snprintf(label,sizeof(label),"HP %d / %d",hp,maximum);
            c.label(722,564,label,paper,1);
        } else if (auto* a=selection()) {
            c.label(722,538,names[int(a->item)],colors[int(a->item)]);
            std::snprintf(label,sizeof(label),"HP %d / %d    %s",a->health,a->maximum,a->mission);
            c.label(722,564,label,paper,1);
        } else {
            c.label(722,538,"CLICK TO ORDER",paper);
            c.label(722,564,"RIGHT CLICK TO CANCEL ONE",muted,1);
        }
        if (battle()) {
            std::snprintf(label,sizeof(label),"ORE %d    CARGO %d",state.ore,state.cargo);
            c.label(722,587,label,amber,1);
            std::snprintf(label,sizeof(label),"FRAME %d    ENEMY SQUADS %d",state.frame,state.squads);
            c.label(722,606,label,muted,1);
        } else {
            c.label(722,587,"REFINERY INCLUDES A MINER",amber,1);
            c.label(722,606,"YARD INCOME 120 / 180 TICKS",muted,1);
        }
    }

    bool contains(int id) const
    {
        return std::find(selected.begin(),selected.end(),id)!=selected.end();
    }

    const Actor* lookup(int id) const
    {
        for (const auto& actor : state.actors)
            if (actor.id==id && !actor.enemy && actor.health>0) return &actor;
        return nullptr;
    }

    const Actor* selection() const
    {
        return selected.empty() ? nullptr : lookup(selected.front());
    }

    void prune()
    {
        selected.erase(std::remove_if(selected.begin(),selected.end(),
                                     [&](int id){return !lookup(id);}),selected.end());
    }

    void toggle(int id)
    {
        auto found=std::find(selected.begin(),selected.end(),id);
        if (found!=selected.end()) selected.erase(found);
        else selected.push_back(id);
    }

    void group(int number, bool assign)
    {
        prune();
        if (assign) {
            notice=recording.assign(state,number,selected) ? "GROUP SET" :
                                                           "SELECT MOBILE UNITS FIRST";
            return;
        }
        std::vector<int> members;
        for (const auto& actor : state.actors) {
            if (actor.group==number && !actor.enemy && actor.health>0)
                members.push_back(actor.id);
        }
        if (members.empty()) {
            notice="GROUP IS EMPTY";
            return;
        }
        selected=std::move(members);
        feedback.select(selected.front());
        notice="GROUP SELECTED";
    }

    bool send(Action action, int x=0, int y=0)
    {
        bool any=false;
        for (int id : selected) {
            if (!recording.issue(state,action,id,x,y)) continue;
            if (!any && action==Action::move) feedback.move(id);
            if (!any && action==Action::attack) feedback.attack(id);
            any=true;
        }
        return any;
    }

    void drag_to(int x, int y)
    {
        drag={std::clamp(x,0,field_width-1),std::clamp(y,top,bottom-1)};
    }

    void release(int x,int y)
    {
        drag_to(x,y);
        auto start=anchor;
        anchor=none;
        if (std::abs(start.x-drag.x)<4 && std::abs(start.y-drag.y)<4) {
            click(start.x,start.y);
            return;
        }
        if (!extend || (selection() && selection()->width>1)) selected.clear();
        for (const auto& actor : state.actors) {
            if (actor.width>1 || actor.enemy || actor.health<=0) continue;
            const auto p=camera.project(actor);
            if (p.x>=std::min(start.x,drag.x) && p.x<=std::max(start.x,drag.x) &&
                p.y>=std::min(start.y,drag.y) && p.y<=std::max(start.y,drag.y)) toggle(actor.id);
        }
        if (!selected.empty()) feedback.select(selected.front());
        notice=selected.empty() ? "NO UNITS SELECTED" : "SELECT A DESTINATION OR SET A GROUP";
    }

    void disk(bool save)
    {
        auto next = SDL_GetTicks() + 100;
        auto progress = [&](int frame, int total) {
            if (SDL_GetTicks() < next) return true;
            while (MainWindow && Keyboard->Check()) {
                const int key=Keyboard->Get();
                if (!(key & WWKEY_RLS_BIT) && (key & 255)==VK_ESCAPE) return false;
            }
            next = SDL_GetTicks() + 50;
            return MainWindow && screen.draw([&](Canvas c) {
                c.box(0,0,width,height,dark);
                c.label(236,260,"RESTORING GAME",paper);
                c.box(236,300,488,8,border);
                c.box(236,300,int(488LL*frame/total),8,cyan);
                c.label(236,332,"ESC CANCEL",muted,1);
            });
        };
        const bool match=battle();
        if (!save) feedback.silence();
        const auto result = save ? recording.save(state) : recording.load(state,progress);
        switch (result) {
        case ReplayResult::ok:
            if (!save) {
                instructions();
                paused = true;
            }
            disk_status = save ? "GAME SAVED TO DISK" : "GAME RESTORED / SPACE RESUME";
            break;
        case ReplayResult::read_only: disk_status="PROFILE IS READ ONLY"; break;
        case ReplayResult::missing: disk_status="NO DISK SAVE FOR THIS MODE"; break;
        case ReplayResult::io_error: disk_status="CANNOT ACCESS DISK SAVE"; break;
        case ReplayResult::limit: disk_status="RECORDING TOO LONG FOR DISK SAVE"; break;
        case ReplayResult::incompatible: disk_status="SAVE INCOMPATIBLE / CURRENT GAME KEPT"; break;
        case ReplayResult::cancelled: disk_status="LOAD CANCELLED / CURRENT GAME KEPT"; break;
        case ReplayResult::failed:
            close();
            failed=!open(state,match,camera.arena);
            recording={};
            instructions();
            disk_status="LOAD FAILED / NEW GAME STARTED";
            break;
        }
        if (!save && !failed) feedback.attach(state.cells);
    }

    void fire(int target)
    {
        notice = send(Action::attack,target) ? "ATTACK ORDERED" : "SELECT A COMBAT UNIT FIRST";
    }

    void click(int x,int y)
    {
        auto cell=pick(x,y);
        if (state.ready!=Item::none) {
            if (recording.issue(state,Action::place,0,cell.x,cell.y)) notice = "BUILDING PLACED";
            return;
        }
        for (auto it=state.actors.rbegin(); it!=state.actors.rend(); ++it) {
            auto p=camera.project(*it);
            bool structure=it->width>1;
            bool hit=structure ? (std::abs(x-p.x)<=12 && y>=p.y-21 && y<=p.y+1) ||
                                 (cell.x>=it->x && cell.x<it->x+it->width &&
                                  cell.y>=it->y && cell.y<it->y+it->height) :
                                 std::abs(x-p.x)+2*std::abs(y-p.y)<=2*radius;
            if (hit) {
                if (it->enemy) {
                    fire(it->id);
                    return;
                }
                if (!extend || structure || (selection() && selection()->width>1)) selected.clear();
                toggle(it->id);
                if (selected.empty()) {
                    notice="NO UNITS SELECTED";
                    return;
                }
                if (contains(it->id)) feedback.select(it->id);
                if (it->item==Item::yard) notice="YARD SELECTED / E TO REPAIR";
                else if (structure) notice="BUILDING SELECTED / E REPAIR / X SELL";
                else if (battle() && it->item!=Item::harvester)
                    notice="CLICK A RED TARGET TO ATTACK OR A TILE TO MOVE";
                else notice="SELECT A DESTINATION";
                return;
            }
        }
        auto* actor=selection();
        if (actor && actor->width==1)
            notice=send(Action::move,cell.x,cell.y) ? "MOVE ORDERED" : "CANNOT MOVE THERE";
    }

    bool produce(Action action)
    {
        const auto& offer=state.offers[int(focus)];
        const bool busy=offer.count>0 && offer.phase!=Phase::paused;
        if (!recording.issue(state,action,focus)) return false;
        feedback.order(action,focus,busy);
        return true;
    }

    bool tick()
    {
        if (camera.arena) feedback.viewport(camera.cx,camera.cy-top,field_width,bottom-top);
        const auto previous=state.ready;
        const auto outcome=state.result;
        if (!step(state)) return false;
        feedback.changed(state,previous,outcome);
        return true;
    }

    bool input(int key)
    {
        const int code=key & 255;
        if (code==VK_SHIFT) shift=!(key & WWKEY_RLS_BIT);
        if (key & WWKEY_RLS_BIT) {
            if (code!=VK_LBUTTON || anchor==none) return false;
            if (state.finished()) { anchor=none; return false; }
            release(short(Keyboard->MouseQX),short(Keyboard->MouseQY));
            return true;
        }
        if (code!=VK_CONTROL && code!=VK_MENU && code!=VK_SHIFT) disk_status="";
        if (scroll(code)) return true;
        if (code=='R' || code==VK_F2) {
            if (code==VK_F2 && !battle() && !state.two_bases) {
                notice=camera.arena && camera.arena->map.starts.size()<2 ?
                    "NEED TWO STARTS FOR SKIRMISH" : "NO ROOM FOR TWO BASES";
                return true;
            }
            const bool skirmish = code=='R' ? battle() : !battle();
            feedback.silence();
            close();
            failed=!open(state,skirmish,camera.arena);
            if (!failed) feedback.attach(state.cells);
            recording={};
            instructions();
        } else if (code==VK_F10 || (code==VK_F6 && !state.finished())) {
            disk(code==VK_F6);
        } else if (code==VK_F9) {
            const bool match=battle();
            if (checkpoint().frame()<0) {
                notice="NO SAVED GAME IN THIS MODE";
            } else {
                feedback.silence();
                if (checkpoint().load(state)) {
                    recording=saved_recording();
                    instructions();
                    if (camera.arena) {
                        auto view=views[battle()];
                        camera.pan(state,view.cx-camera.cx,view.cy-camera.cy);
                        camera.follow=view.follow;
                    }
                    notice="GAME LOADED";
                } else {
                    close();
                    failed=!open(state,match,camera.arena);
                    recording={};
                    instructions();
                    notice="LOAD FAILED / NEW GAME STARTED";
                }
                if (!failed) feedback.attach(state.cells);
            }
        } else if (state.finished()) {
            return false;
        } else if (code==VK_F5) {
            if (checkpoint().save()) {
                saved_recording()=recording;
                views[battle()]={camera.cx,camera.cy,camera.follow};
                notice="SAVED FOR THIS WINDOW ONLY";
            } else notice="SAVE FAILED";
        } else if (code==VK_SPACE) {
            paused=!paused;
        } else if (code=='A' && battle()) {
            int target=-1;
            for (const auto& a : state.actors)
                if (a.enemy && a.item==Item::yard) target=a.id;
            fire(target);
        } else if (code=='G' && battle()) {
            notice=send(Action::guard) ? "GUARD THE AREA" : "SELECT A COMBAT UNIT FIRST";
        } else if (code=='S' && battle()) {
            notice=send(Action::stop) ? "STOP ORDERED" : "SELECT A COMBAT UNIT FIRST";
        } else if (code=='E') {
            auto* actor=selection();
            notice=actor && recording.issue(state,Action::repair,actor->item) ? "REPAIR TOGGLED" : "SELECT A DAMAGED BUILDING";
        } else if (code=='X') {
            auto* actor=selection();
            if (actor && recording.issue(state,Action::sell,actor->item)) {
                notice="SELLING BUILDING";
                selected.clear();
            } else notice="SELECT A SELLABLE BUILDING";
        } else if (code=='H') {
            if (recording.issue(state,Action::harvest)) {
                feedback.order(Action::harvest,Item::harvester,false);
                notice="MINING ORDERED";
            } else notice="NO AVAILABLE MINER";
        } else if (code=='P') {
            if (state.offers[int(focus)].phase==Phase::paused)
                notice=produce(Action::order) ? "RESUMED" : "CANNOT RESUME";
            else
                notice=produce(Action::suspend) ? "ON HOLD" : "NO ACTIVE ORDER";
        } else if (code=='C') {
            notice=produce(Action::cancel) ? "CANCELLED ONE ORDER" : "NO ORDER TO CANCEL";
        } else if (code>='1' && code<='6' && (key & (WWKEY_CTRL_BIT|WWKEY_ALT_BIT))) {
            group(code-'0', key & WWKEY_CTRL_BIT);
        } else if (code>='1' && code<='6') {
            focus=Item(code-'1');
            notice=produce(Action::order) ? "ORDER ACCEPTED" : "ORDER UNAVAILABLE";
        } else if (code==VK_LBUTTON || code==VK_RBUTTON) {
            const int x=Keyboard->MouseQX, y=Keyboard->MouseQY;
            if (x>=field_width+16 && x<width-16 && y>=card_y && y<card_y+int(state.offers.size())*spacing &&
                (y-card_y)%spacing<card_height) {
                focus=Item((y-card_y)/spacing);
                if (code==VK_RBUTTON)
                    notice=produce(Action::cancel) ? "CANCELLED ONE ORDER" : "NO ORDER TO CANCEL";
                else
                    notice=produce(Action::order) ? "ORDER ACCEPTED" : "ORDER UNAVAILABLE";
            } else if (code==VK_LBUTTON && x<field_width && y>=top && y<bottom) {
                if (state.ready==Item::none) {
                    // WWKeyboardClass sends coordinates with both press and release.
                    // Delay the click so a drag never also orders a move.
                    anchor=drag={x,y};
                    extend=shift || Keyboard->Down(KN_LSHIFT);
                    return false;
                }
                click(x,y);
            } else {
                anchor=none;
                selected.clear();
            }
        } else return false;
        return true;
    }
};

bool key_event(SDL_Scancode key, bool down, SDL_Keymod mods=SDL_KMOD_NONE)
{
    SDL_Event event{};
    event.type=down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode=key;
    event.key.down=down;
    event.key.mod=mods;
    return SDL_PushEvent(&event);
}

bool drag_event(Point point, bool down)
{
    SDL_Event event{};
    event.type=down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button=SDL_BUTTON_LEFT;
    event.button.down=down;
    event.button.clicks=1;
    int count=0;
    auto** windows=SDL_GetWindows(&count);
    if (windows && count==1) event.button.windowID=SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    return event.button.windowID &&
           ra2::window::to_window(point.x,point.y,&event.button.x,&event.button.y) &&
           SDL_PushEvent(&event);
}

bool exercise(Scene& scene, ra2::game::Screen& screen)
{
    using namespace ra2::events;
    auto& state=scene.state;
    auto draw=[&] { return screen.draw([&](Canvas c){scene.draw(c);}) && scene.drawn; };
    auto change=[&] {
        auto start=SDL_GetTicks();
        while (MainWindow && SDL_GetTicks()-start<1500) {
            if (!Keyboard->Check()) Sleep(1);
            else if (scene.input(Keyboard->Get())) return !scene.failed && draw();
        }
        return false;
    };
    auto key=[&](SDL_Scancode code) { return push_key(code) && change(); };
    auto advance=[&](int frames) {
        while (frames--) if (!scene.tick()) return false;
        return draw();
    };
    if (scene.camera.arena) {
        auto& camera=scene.camera;
        auto click=[&](Point p) { return push_click(p) && change(); };
        const auto home=Point{camera.cx,camera.cy};
        if (!key(SDL_SCANCODE_LEFT) || !key(SDL_SCANCODE_UP)) return false;
        if (Point{camera.cx,camera.cy}==home &&
            (!key(SDL_SCANCODE_RIGHT) || !key(SDL_SCANCODE_DOWN) || Point{camera.cx,camera.cy}==home))
            return false;
        if (!key(SDL_SCANCODE_HOME) || !(Point{camera.cx,camera.cy}==home)) return false;
        if (!click(camera.project(state.actors.front())) || !scene.selection() ||
            scene.selection()->item!=Item::yard) return false;
        if (!key(SDL_SCANCODE_1) || !advance(130) || state.ready!=Item::barracks) return false;
        bool placed=false;
        for (auto i : camera.visible) {
            auto tile=state.cells[i];
            if (!tile.local || !can_place(tile.x,tile.y)) continue;
            Point p=camera.project(tile.x,tile.y);
            if (!camera.on_screen(p) || !(scene.pick(p.x,p.y)==Point{tile.x,tile.y})) continue;
            if (!click(p) || state.ready!=Item::none) return false;
            placed=true;
            break;
        }
        if (!placed || !key(SDL_SCANCODE_3) || !advance(20) || !key(SDL_SCANCODE_F5) ||
            !key(SDL_SCANCODE_END) || !advance(3) || !key(SDL_SCANCODE_F9) || state.frame!=150 ||
            !(Point{camera.cx,camera.cy}==home) || !advance(145)) return false;
        bool trained=false;
        for (const auto& a : state.actors)
            if (a.item==Item::infantry && !a.enemy) trained=true;
        if (!trained || !key(SDL_SCANCODE_TAB) || camera.follow<0) return false;
        const auto* unit=scene.lookup(camera.follow);
        if (!unit || !camera.on_screen(camera.project(*unit)) ||
            !click(camera.project(*unit)) || !scene.selection()) return false;
        if (!key(SDL_SCANCODE_HOME) || camera.follow!=-1) return false;
        const bool battle=scene.battle();
        if (!state.two_bases && (!key(SDL_SCANCODE_F2) || scene.battle() || state.frame!=295)) return false;
        std::printf("ra2: %s map %zu cells, base (%d,%d), %zu TMP tiles, pan, select, train, F5/F9, follow OK\n",
                    battle ? "skirmish" : "production",state.cells.size(),
                    int(state.actors.front().x),int(state.actors.front().y),camera.drawn_tiles);
        return true;
    }
    if (!key(SDL_SCANCODE_SPACE) || !scene.paused || !key(SDL_SCANCODE_SPACE) || scene.paused)
        return false;
    if (!key(SDL_SCANCODE_F9) || state.frame || scene.checkpoint().frame()!=-1) return false;
    if (scene.battle()) {
        auto click = [&](int x,int y) { return push_click(scene.project(x,y)) && change(); };
        auto chord=[&](SDL_Scancode modifier, SDL_Scancode digit) {
            const auto mods=modifier==SDL_SCANCODE_LALT ? SDL_KMOD_ALT : SDL_KMOD_CTRL;
            return key_event(modifier,true,mods) && key_event(digit,true,mods) &&
                   key_event(digit,false,mods) && key_event(modifier,false) && change();
        };
        auto toggle=[&](int x,int y) {
            return key_event(SDL_SCANCODE_LSHIFT,true,SDL_KMOD_SHIFT) &&
                   push_click(scene.project(x,y)) && key_event(SDL_SCANCODE_LSHIFT,false) && change();
        };
        auto a=scene.project(18,17), b=scene.project(18,21);
        if (!drag_event({a.x+15,a.y-17},true) || !drag_event({b.x-15,b.y+17},false) ||
            !change() || scene.selected.size()!=2) return false;
        if (!chord(SDL_SCANCODE_LCTRL,SDL_SCANCODE_1) ||
            state.offers[0].phase!=Phase::available || scene.selection()->group!=1 ||
            !key(SDL_SCANCODE_F5)) return false;
        if (!toggle(18,17) || scene.selected.size()!=1 || scene.selection()->item!=Item::infantry ||
            !chord(SDL_SCANCODE_LCTRL,SDL_SCANCODE_2) || scene.selection()->group!=2 ||
            !chord(SDL_SCANCODE_LALT,SDL_SCANCODE_1) || scene.selected.size()!=1 ||
            scene.selection()->item!=Item::vehicle || !toggle(18,21) || scene.selected.size()!=2)
            return false;
        if (!key(SDL_SCANCODE_F9) || !chord(SDL_SCANCODE_LALT,SDL_SCANCODE_1) ||
            scene.selected.size()!=2 || !click(22,18) || !advance(16)) return false;
        int moving=0;
        for (const auto& unit : state.actors) if (!unit.enemy && unit.moving) ++moving;
        if (moving!=2 || !key(SDL_SCANCODE_S) || !advance(2) || !key(SDL_SCANCODE_G) ||
            !advance(2) || !key(SDL_SCANCODE_F9) || !chord(SDL_SCANCODE_LALT,SDL_SCANCODE_1) ||
            !key(SDL_SCANCODE_A) || !advance(6)) return false;
        int attacking=0;
        for (const auto& unit : state.actors) if (!unit.enemy && unit.targeting) ++attacking;
        if (attacking!=2 || !key(SDL_SCANCODE_R) || !scene.selected.empty()) return false;
        std::puts("ra2: drag, Shift toggle, Ctrl assign, Alt recall, grouped move, attack and F9 OK");
        if (!click(18,17) || !scene.selection() || scene.selection()->item!=Item::vehicle ||
            !key(SDL_SCANCODE_G) || !advance(1) || !key(SDL_SCANCODE_S) || !advance(1) ||
            !click(27,14) || !click(18,21) || !scene.selection() ||
            scene.selection()->item!=Item::infantry || !key(SDL_SCANCODE_A)) return false;
        auto fight = [&] {
            bool shot = false;
            for (int i=0; i<1600 && !state.finished(); ++i) {
                if (!scene.tick()) return false;
                if (!shot && !state.shots.empty()) {
                    shot = true;
                    if (!draw()) return false;
                }
            }
            return shot && state.finished() && draw();
        };
        if (!fight() || state.result!=Outcome::victory) return false;
        const int won = state.frame;
        if (!key(SDL_SCANCODE_R) || state.frame || !scene.battle() || !advance(440) ||
            !key(SDL_SCANCODE_F5) || scene.checkpoint().frame()!=440 ||
            !fight() || state.result!=Outcome::defeat || !state.squads) return false;
        const int lost=state.frame, teams=state.squads;
        if (!key(SDL_SCANCODE_F9) || state.frame!=440 || !fight() || state.frame!=lost ||
            state.result!=Outcome::defeat || state.squads!=teams) return false;
        std::printf("ra2: yard destroyed in %d ticks, lost to %d squads in %d ticks\n",
                    won,state.squads,state.frame);
        return key(SDL_SCANCODE_F2) && !scene.battle() && state.actors.size()==1 &&
               scene.checkpoint().frame()==-1 && key(SDL_SCANCODE_1) && advance(50) &&
               key(SDL_SCANCODE_F5) && key(SDL_SCANCODE_F2) && scene.battle() &&
               !state.frame && state.actors.size()==4 && key(SDL_SCANCODE_F9) && state.frame==440;
    }
    if (!push_click(Point{780,card_y+spacing+20}) || !change() || !advance(24) ||
        !key(SDL_SCANCODE_P) || state.offers[1].phase!=Phase::paused ||
        !key(SDL_SCANCODE_C) || state.credits!=1200) return false;
    if (!key(SDL_SCANCODE_1) || !advance(130) || state.ready!=Item::barracks ||
        !push_click(scene.project(16,18)) || !change() || state.ready!=Item::barracks ||
        !push_click(scene.project(13,19)) || !change() || state.ready!=Item::none) return false;
    if (!key(SDL_SCANCODE_2) || !key(SDL_SCANCODE_3) || !advance(240) ||
        !push_click(scene.project(19,17)) || !change() || state.ready!=Item::none ||
        !key(SDL_SCANCODE_4) || !key(SDL_SCANCODE_4) || state.offers[3].count!=2 ||
        !key(SDL_SCANCODE_F5) || !advance(40) || !key(SDL_SCANCODE_C) ||
        state.offers[3].count!=1 || !key(SDL_SCANCODE_F9) || state.offers[3].count!=2 ||
        !push_click(Point{780,card_y+3*spacing+20},SDL_BUTTON_RIGHT) || !change() ||
        state.offers[3].count!=1 || !advance(340)) return false;
    if (state.actors.size()!=5 || state.actors.back().item!=Item::vehicle) return false;
    const auto vehicle=state.actors.back();
    if (!push_click(scene.project(vehicle.x,vehicle.y)) || !change() ||
        !push_click(scene.project(25,16)) || !change() || !advance(240) ||
        std::round(state.actors.back().x)!=25 || std::round(state.actors.back().y)!=16) return false;
    if (!drag_event({0,top},true) || !drag_event({field_width-1,bottom-1},false) ||
        !change() || scene.selected.size()!=2 ||
        !key_event(SDL_SCANCODE_LCTRL,true,SDL_KMOD_CTRL) || !key(SDL_SCANCODE_6) ||
        !key_event(SDL_SCANCODE_LCTRL,false) || scene.selection()->group!=6 ||
        state.offers[5].phase!=Phase::available) return false;
    const int factory_ticks=state.frame;
    if (!key(SDL_SCANCODE_R) || !push_click(scene.project(16,18)) || !change() ||
        !key(SDL_SCANCODE_E) || !advance(50) || state.supply!=100 || state.credits!=1160 ||
        !key(SDL_SCANCODE_5) || !advance(320) || !push_click(scene.project(16,22)) ||
        !change() || !advance(480) || state.ore>=48 || state.drain!=60) return false;
    if (!key(SDL_SCANCODE_6) || !advance(140) || !push_click(scene.project(14,16)) ||
        !change() || !advance(60) || state.supply!=200 ||
        !push_click(scene.project(14,16)) || !change() || !key(SDL_SCANCODE_X) ||
        !advance(60) || state.supply!=100) return false;
    std::printf("ra2: %d production ticks, %d economy ticks with repair, mining and sale\n",
                factory_ticks,state.frame);
    return key(SDL_SCANCODE_R) && !state.frame && state.actors.size()==1 && key(SDL_SCANCODE_1);
}

int run(bool self_test, bool battle, const encounter::Battlefield* field)
{
    ra2::game::Screen screen(width,height);
    State state;
    if (!screen.frame()) return 1;
    Camera camera(*screen.frame(),field);
    if (!open(state,battle,field)) {
        std::fputs("ra2: no room for the starting bases on this map\n",stderr);
        return 1;
    }
    struct Cleanup { ~Cleanup() { close(); } } cleanup;
    Scene scene(state,screen,self_test,std::move(camera));
    auto draw=[&] { return screen.draw([&](Canvas c){scene.draw(c);}); };
    if (!draw()) return 1;
    if (self_test) return exercise(scene,screen) ? 0 : 1;
    auto next=SDL_GetTicks();
    while (MainWindow) {
        scene.feedback.poll();
        bool dirty=false;
        while (MainWindow && Keyboard->Check()) {
            const int key=Keyboard->Get();
            if ((key&255)==VK_ESCAPE) return 0;
            dirty |= scene.input(key);
            if (scene.failed) return 1;
        }
        if (!MainWindow) break;
        auto now=SDL_GetTicks();
        if (GameInFocus && !scene.paused && !state.finished() && now>=next) {
            if (!scene.tick()) return 1;
            next=now+33;
            dirty=true;
        }
        POINT mouse{};
        if (!GameInFocus) {
            dirty |= !(scene.anchor==none);
            scene.anchor=none;
            scene.shift=false;
        }
        if (GetCursorPos(&mouse)) {
            if (!(scene.anchor==none)) {
                auto old=scene.drag;
                scene.drag_to(mouse.x,mouse.y);
                dirty |= !(old==scene.drag);
            }
            auto hover=scene.pick(mouse.x,mouse.y);
            dirty |= !(hover==scene.hover);
            scene.hover=hover;
        }
        if (dirty && !draw()) return 1;
        Sleep(8);
    }
    return 0;
}
} // namespace

int view(bool self_test, const encounter::Battlefield* field) { return run(self_test,false,field); }
int skirmish(bool self_test, const encounter::Battlefield* field) { return run(self_test,true,field); }
} // namespace ra2::simulation::production
