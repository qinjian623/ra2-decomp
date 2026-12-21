// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include "always.h"
#include "_surface.h"
#include "dsurface.h"
#include "keyboard.h"
#include "winstub.h"
#include "terrain_board.h"
#include "terrain_view.h"
#include "pixels.h"
#include "input_events.h"

extern KeyboardClass* Keyboard;

namespace {
using namespace ra2::simulation;
using namespace ra2::pixels;
using namespace ra2::events;
constexpr int width = terrain_width, height = terrain_height;
constexpr int rx = 18, ry = 9;
constexpr Point none{-1, -1};
constexpr bool same(Point a, Point b) { return a.x == b.x && a.y == b.y; }

struct Projection {
    int cx = width/2, cy = 309;

    explicit Projection(const Board& board)
    {
        int xmin = 10000, xmax = -10000, ymin = 10000, ymax = -10000;
        for (auto& tile : board.tiles) {
            const auto p = tile.cell;
            xmin = std::min(xmin,p.x-p.y);
            xmax = std::max(xmax,p.x-p.y);
            ymin = std::min(ymin,p.x+p.y);
            ymax = std::max(ymax,p.x+p.y);
        }
        cx -= (xmin+xmax)*rx/2;
        cy -= (ymin+ymax)*ry/2;
    }
    Point project(Point c) const { return {cx+(c.x-c.y)*rx, cy+(c.x+c.y)*ry}; }
    Point unit(const Board& b) const
    {
        return {cx + int(std::lround((b.walker_x-b.walker_y)*rx)),
                cy + int(std::lround((b.walker_x+b.walker_y)*ry))};
    }

    Point pick(const Board& board, int x, int y) const
    {
        for (const Tile& tile : board.tiles) {
            if (!tile.local) continue;
            auto p = project(tile.cell);
            if (std::abs(x-p.x) + 2*std::abs(y-p.y) <= rx) return tile.cell;
        }
        return none;
    }
};

void draw_map(Canvas canvas, const Board& board, const Projection& projection, Point hover)
{
    canvas.box(0, 0, width, height, dark);
    canvas.box(0, 76, width, 490, rgb(0x101f28));
    for (int y=96; y<556; y+=18)
        for (int x=12; x<width; x+=36) canvas.box(x, y, 2, 2, rgb(0x1e3139));

    constexpr Color plains[] = {rgb(0x448878), rgb(0x498e7d), rgb(0x488674), rgb(0x408270)};
    constexpr Color isolated[] = {rgb(0x55616e),rgb(0x515f6a),rgb(0x525c67),rgb(0x556370)};
    constexpr Color stone[] = {rgb(0xb58b59),rgb(0xbd9162),rgb(0xc19663),rgb(0xb18b60)};
    const Color sea = rgb(0x2d6d95);
    unsigned accessible = 0;
    const Tile* selected = nullptr;
    bool pass = false;
    for (const auto& tile : board.tiles) {
        Point p = projection.project(tile.cell);
        const int x = p.x, y = p.y;
        const unsigned noise = (tile.cell.x*17 + tile.cell.y*31 + tile.cell.x*tile.cell.y) & 3;
        Color fill = tile.reachable ? plains[noise] : isolated[noise];
        Color line = tile.reachable ? rgb(0x345d59) : rgb(0x3f4c58);
        if (tile.local && tile.reachable) ++accessible;
        if (!tile.local) {
            fill = rgb(0x23383d);
            line = rgb(0x1c2d33);
        }
        if (tile.terrain == Terrain::water) {
            fill = sea;
            line = rgb(0x265775);
        }
        if (tile.terrain == Terrain::ridge) {
            fill = tile.local ? stone[noise] : rgb(0x625844);
            line = rgb(0x6e563f);
        }
        canvas.diamond(x, y, ry, line);
        canvas.diamond(x, y, ry-1, fill);
        if (tile.local && tile.terrain == Terrain::ridge) {
            canvas.diamond(x,y-2,6,rgb(0xd2a66e));
            canvas.diamond(x,y-3,5,fill);
        } else if (tile.terrain == Terrain::water) {
            canvas.box(x-6+noise,y-2,7,1,rgb(0x6aacc2));
            canvas.box(x+1,y+1,5,1,rgb(0x4c8fb0));
        } else if (tile.local && noise == 2) {
            canvas.box(x+3, y-3, 1, 3, line);
            canvas.box(x+5, y-2, 1, 2, line);
        }
        if (same(hover, tile.cell)) selected = &tile;
        if (same(tile.cell, gap)) pass = tile.terrain == Terrain::plain;
    }
    // These are the actual cells returned by AStarClass for InfantryClass.
    // Test_Cell_Walk may return a different estimate for the same endpoints.
    for (auto color : {dark, cyan}) {
        for (size_t i = 1; i < board.route.size(); ++i) {
            auto from = projection.project(board.route[i-1]);
            auto to = projection.project(board.route[i]);
            canvas.line(from, to, color == dark ? 2 : 1, color);
        }
    }
    for (auto cell : board.route) {
        auto p = projection.project(cell);
        canvas.box(p.x-3,p.y-3,7,7,dark);
        canvas.box(p.x-2,p.y-2,5,5,paper);
    }
    auto port = projection.project(gap);
    canvas.diamond(port.x,port.y,9,amber);
    canvas.diamond(port.x,port.y,8,dark);
    canvas.diamond(port.x,port.y,6,pass ? plains[1] : stone[0]);
    canvas.box(port.x-5,port.y-1,11,2,amber);
    if (!pass) canvas.box(port.x-1,port.y-4,2,8,amber);
    if (selected) {
        auto p = projection.project(hover);
        for (int y = -9; y <= 9; ++y) {
            int offset = 18-2*std::abs(y);
            canvas.box(p.x-offset-1,p.y+y,3,1,paper);
            canvas.box(p.x+offset-1,p.y+y,3,1,paper);
        }
    }
    auto a = projection.project(board.start), b = projection.project(board.goal);
    canvas.marker(a.x,a.y,"A",cyan);
    canvas.marker(b.x,b.y,"B",amber);
    if (board.walking || board.arrived) {
        // Show the locomotor's actual position, including sub-cell offsets.
        auto p = projection.unit(board);
        canvas.diamond(p.x,p.y,7,dark);
        canvas.diamond(p.x,p.y,5,amber);
        canvas.box(p.x-4,p.y-6,9,10,dark);
        canvas.box(p.x-2,p.y-4,5,6,paper);
        canvas.box(p.x-5,p.y-12,11,9,dark);
        canvas.box(p.x-3,p.y-10,7,5,amber);
    }

    char label[64];
    canvas.box(0,75,width,1,border);
    canvas.box(0,565,width,1,border);
    canvas.box(33,24,5,29,cyan);
    canvas.label(53,20,"TERRAIN",paper,3);
    canvas.label(53,49,"MAPCLASS / ASTARCLASS",muted,1);
    canvas.label(284,20,"REACHABLE CELLS",muted,1);
    std::snprintf(label, sizeof(label), "%u", accessible);
    canvas.label(284,34,label,cyan,3);
    canvas.label(439,20,"RIDGE PASS",muted,1);
    canvas.label(439,34,pass ? "OPEN" : "CLOSED",paper,3);
    canvas.label(602,20,"DISTANCE ESTIMATE",muted,1);
    std::snprintf(label, sizeof(label), "%d", board.distance);
    canvas.label(602,34,board.distance < 0 ? "-" : label,paper,3);
    canvas.label(770,20,"INFANTRY STEPS",muted,1);
    if (!board.route.empty()) std::snprintf(label, sizeof(label), "%zu", board.route.size()-1);
    const char* unavailable = board.distance < 0 ? "NO ROUTE" : "NO PATH";
    canvas.label(770,34,board.route.empty() ? unavailable : label,amber,3);
    if (selected) {
        std::snprintf(label, sizeof(label), "CELL %d,%d  /  %s", hover.x, hover.y,
            selected->terrain == Terrain::ridge ? "RIDGE" :
            selected->terrain == Terrain::water ? "WATER" :
            selected->reachable ? "REACHABLE" : "ISOLATED");
        canvas.label(32,94,label,paper);
    }
    if (board.arrived) canvas.label(566,94,"ARRIVED",cyan);
    if (board.walking) canvas.label(566,94,"WALKING",cyan);
    canvas.box(736,87,76,28,border);
    canvas.label(745,94,"ENTER",paper);
    canvas.label(824,94,board.walking ? "STOP" : "WALK",board.route.empty() ? muted : cyan);
    auto legend = [&](int x, Color color, const char* text) {
        canvas.box(x,519,12,12,color);
        canvas.label(x+20,519,text,muted,2);
    };
    legend(143,plains[1],"REACHABLE");
    legend(348,isolated[0],"ISOLATED");
    legend(540,stone[1],"RIDGE");
    legend(700,sea,"WATER");
    auto key = [&](int x, const char* name, const char* hint) {
        const int w = int(std::strlen(name))*12 + 16;
        canvas.box(x,588,w,28,border);
        canvas.label(x+9,595,name,paper);
        canvas.label(x+w+10,595,hint,muted);
    };
    key(27,"LMB","RIDGE");
    key(178,"RMB","GOAL");
    key(316,"MMB","START");
    key(468,"SPACE","PASS");
    key(640,"R","RESET");
    key(787,"ESC","EXIT");
}

bool paint(DSurface& screen, DSurface& image, const Board& board, const Projection& p, Point hover)
{
    auto* pixels = static_cast<Color*>(image.Lock());
    if (!pixels) return false;
    draw_map({pixels, image.Stride()/2, width, height}, board, p, hover);
    if (!image.Unlock()) return false;
    if (!screen.Blit_From(screen.Get_Rect(), image, image.Get_Rect(), false, false)) return false;
    Wait_Blit();
    return true;
}

struct CloseBoard {
    ~CloseBoard() { close(); }
};
struct ResetVideo {
    ~ResetVideo() {
        PaletteSurface = nullptr;
        Reset_Video_Mode();
    }
};

bool process(Board& board, const Projection& p, int key)
{
    if (key & WWKEY_RLS_BIT) return false;
    const Point pos = p.pick(board, Keyboard->MouseQX, Keyboard->MouseQY);
    switch (key & 255) {
    case VK_RETURN:
        if (board.walking) { stop_walk(board); return true; }
        return begin_walk(board);
    case 'R': return reset(board);
    case VK_SPACE: return toggle(board, gap);
    case VK_LBUTTON: return toggle(board, pos);
    case VK_MBUTTON: return set_start(board, pos);
    case VK_RBUTTON: return set_goal(board, pos);
    default: return false;
    }
}
} // namespace

int terrain_view(bool self_test, bool close_window)
{
    using namespace ra2::simulation;
    Board board;
    if (!open(board)) return 1;
    CloseBoard done;
    ResetVideo video;
    Prep_Direct_Draw();
    if (!DirectDrawObject || !Set_Video_Mode(MainWindow, width, height, 16)) return 1;
    std::unique_ptr<DSurface> screen(DSurface::Create_Primary());
    if (!screen || screen->Bytes_Per_Pixel() != 2) return 1;
    DSurface back(width, height, true);
    Projection projection(board);
    Point hover = none;
    auto draw = [&] { return paint(*screen, back, board, projection, hover); };
    if (!draw()) return 1;
    std::printf("ra2: MapClass %zu cells, Test_Cell_Walk estimate %d, InfantryClass %zu steps\n",
                board.tiles.size(), board.distance, board.route.empty() ? 0 : board.route.size()-1);
    if (self_test) {
        // Exercise SDL mouse -> Windows_Procedure -> WWKeyboardClass -> map.
        auto changed = [&] {
            auto start = GetTickCount();
            while (MainWindow && GetTickCount()-start < 1500) {
                if (!Keyboard->Check()) Sleep(1);
                else if (process(board, projection, Keyboard->Get())) return draw();
            }
            return false;
        };
        if (board.distance != 14 || board.route.size() != 15) return 1;
        if (!push_click(projection.project(gap)) || !changed() ||
            board.distance != -1 || !board.route.empty()) return 1;
        if (!push_key(SDL_SCANCODE_SPACE) || !changed() || board.distance != 14) return 1;
        if (!push_click(projection.project({17,18})) || !changed() ||
            board.distance != 10 || board.route.size() != 10) return 1;
        std::puts("ra2: blocked, reopened, then shortcut: estimate 10, Find_Path 9 steps");
        if (!push_click(projection.project({14,20}), SDL_BUTTON_MIDDLE) || !changed() ||
            !same(board.start, {14,20})) return 1;
        if (!push_click(projection.project({19,18}), SDL_BUTTON_RIGHT) || !changed() ||
            !same(board.goal, {19,18})) return 1;
        if (!push_key(SDL_SCANCODE_R) || !changed() || board.route.size() != 15) return 1;
        if (!push_key(SDL_SCANCODE_RETURN) || !changed() || !board.walking) return 1;
        bool crossed = false;
        unsigned frames = 0;
        while (board.walking && frames < 1000) {
            if (!step_walk(board)) return 1;
            ++frames;
            if (std::lround(board.walker_x) == gap.x && std::lround(board.walker_y) == gap.y)
                crossed = true;
            if (frames % 40 == 0 && !draw()) return 1;
        }
        if (!crossed || !board.arrived || !draw()) return 1;
        std::printf("ra2: WalkLocomotion crossed the pass and arrived after %u frames\n", frames);
        if (!close_window) return 0;
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        if (!SDL_PushEvent(&quit)) return 1;
        const auto start = GetTickCount();
        while (MainWindow && GetTickCount()-start < 1500) {
            if (Keyboard->Check()) Keyboard->Get();
            else Sleep(1);
        }
        return MainWindow ? 1 : 0;
    }
    auto next_frame = SDL_GetTicks();
    while (MainWindow) {
        bool dirty = false;
        while (MainWindow && Keyboard->Check()) {
            int key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            dirty |= process(board, projection, key);
        }
        if (!MainWindow) break;
        auto now = SDL_GetTicks();
        if (board.walking && GameInFocus && now >= next_frame) {
            dirty |= step_walk(board);
            next_frame = now + 16;
        }
        POINT cursor{};
        if (GetCursorPos(&cursor)) {
            auto where = projection.pick(board, cursor.x, cursor.y);
            dirty |= !same(where, hover);
            hover = where;
        }
        if (dirty && !draw()) return 1;
        Sleep(8);
    }
    return 0;
}
