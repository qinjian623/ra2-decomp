// SPDX-License-Identifier: GPL-3.0-or-later
// Optional integration test. Only input for the private SDL window is queued.
// Keep the real menu layout, game loop, end-of-match animation and score timer.
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "input_events.h"
#include "capture.h"
#include "metal_batch.h"
#include "always.h"
#include "globals.h"
#include "conquer.h"
#include "session.h"
#include "scenario.h"
#include "house.h"
#include "goptions.h"
#include "building.h"
#include "tactical.h"
#include "_tactica.h"
#include "_map.h"
#include "_rect.h"
#include "win.h"
#include "windlg.h"
#include "_xmouse.h"

void Run_Original_Menu();

namespace {
bool sweep = false;
int battle_width = 800, battle_height = 600;
enum class Action { ready, button, click, key, move, down, up, playing, paused, resumed, deployed, aim, sell, score, returned };
struct Step {
    Action action;
    int wait, a = 0, b = 0;
};

struct Test {
    std::vector<Step> input;
    int players;
    size_t next = 0;
    int dialog = -1;
    Uint64 due = 0, deadline = 0, clicked = 0, left = 0, button_ready = 0;
    bool done = false;
    bool busy = false;
    static constexpr int score_moves = 270;
    int moves = 0;
    std::array<std::atomic<Uint64>, score_moves> posted{};
    std::vector<double> latency;
    std::thread worker;
    std::atomic<bool> cancel{false};
    int last_move = -1;
    int paused_frame = -1;
    POINT yard{};
    bool measuring = false;
    Uint64 last_present = 0;
    std::vector<double> intervals;
    ra2::gpu::Stats score_start{};

    static void present(void* ctx, unsigned long long tick)
    {
        auto& test = *static_cast<Test*>(ctx);
        if (test.dialog == 264 && test.measuring) {
            if (test.last_present) test.intervals.push_back((tick - test.last_present) / 1.e6);
            test.last_present = tick;
        }
        if (test.moves && MouseCursor && MouseCursor->Get_Mouse_Y() == 340) {
            int index = MouseCursor->Get_Mouse_X() - 210;
            if (index > test.last_move && index < test.moves) {
                auto sent = test.posted[index].load();
                if (sent && sent <= tick) {
                    test.latency.push_back((tick - sent) / 1.e6);
                    test.last_move = index;
                }
            }
        }
    }

    ~Test() {
        cancel = true;
        if (worker.joinable()) worker.join();
    }

    void pointer_sweep(int samples)
    {
        latency.clear();
        last_move = -1;
        int count = 0;
        auto** windows = SDL_GetWindows(&count);
        auto id = count == 1 && windows ? SDL_GetWindowID(windows[0]) : 0;
        SDL_free(windows);
        if (!id) fail("test window");
        std::vector<SDL_FPoint> path(samples);
        for (int i = 0; i < samples; ++i) {
            posted[i] = 0;
            if (!ra2::window::to_window(float(210+i), 340, &path[i].x, &path[i].y))
                fail("test pointer coordinates");
        }
        moves = samples;
        worker = std::thread([this, id, path] {
            auto start = SDL_GetTicksNS();
            for (int i = 0; i < int(path.size()) && !cancel; ++i) {
                const auto deadline = start + (i + 1) * 16666667ull;
                auto now = SDL_GetTicksNS();
                if (deadline > now) SDL_DelayNS(deadline - now);
                SDL_Event event{};
                event.type = SDL_EVENT_MOUSE_MOTION;
                event.motion.windowID = id;
                event.motion.x = path[i].x;
                event.motion.y = path[i].y;
                posted[i] = SDL_GetTicksNS();
                if (!SDL_PushEvent(&event)) { posted[i] = 0; break; }
            }
        });
    }

    void measure_pointer(const char* label)
    {
        if (!moves) return;
        worker.join();
        if (!posted[moves - 1] || latency.empty()) fail("no cursor samples");
        std::sort(latency.begin(), latency.end());
        auto size = latency.size();
        std::printf("ra2: %s cursor displayed=%zu/%d event-to-present p50=%.2fms p95=%.2fms max=%.2fms\n",
                    label, size, moves, latency[size / 2], latency[(size - 1) * 95 / 100], latency.back());
        moves = 0;
    }

    void measure_score()
    {
        // Measure the steady results animation, excluding its transitions.
        measure_pointer("score");
        const size_t n = intervals.size();
        if (n < 2) fail("too few score frames");
        double total = 0;
        for (double us : intervals) total += us;
        std::sort(intervals.begin(), intervals.end());
        auto now = ra2::gpu::stats();
        std::printf("ra2: score presentations=%zu elapsed=%.1fms interval p50=%.2fms p95=%.2fms max=%.2fms over50=%td waits=%llu\n",
            n, total, intervals[n / 2], intervals[(n - 1) * 95 / 100], intervals.back(),
            intervals.end() - std::upper_bound(intervals.begin(), intervals.end(), 50.0), now.waits - score_start.waits);
    }

    explicit Test(int count) : players(count)
    {
        auto button = [&](int id, int control) { input.push_back({Action::button, 800, id, control}); };
        auto click = [&](int x, int y) { input.push_back({Action::click, 310, x, y}); };
        auto key = [&](SDL_Scancode code, int ms = 160) { input.push_back({Action::key, ms, code}); };
        auto move = [&](int x, int y) { input.push_back({Action::move, 115, x, y}); };
        button(226, 1667); // Single player
        button(256, 1401); // Skirmish
        if (players == 8) {
            button(258, 1450); // Choose map
            input.push_back({Action::ready, 300, 107});
            click(400,136);
            key(SDL_SCANCODE_END, 410);
            click(401,308); // Irvine, California
            button(107, 1733);
            input.push_back({Action::ready, 300, 258});
            for (int y : {123,149,175,201,227,253}) {
                click(201,y);
                key(SDL_SCANCODE_DOWN);
                key(SDL_SCANCODE_RETURN, 270);
            }
            click(514,68);
            key(SDL_SCANCODE_DOWN);
            key(SDL_SCANCODE_RETURN, 320);
        }
        button(258, 1559); // Start
        move(271,415);
        input.push_back({Action::playing, 600});
        key(SDL_SCANCODE_ESCAPE, 700);
        if (sweep) input.push_back({Action::paused, 1350});
        button(181, 1670);
        input.push_back({Action::resumed, 250});
        move(18,50);
        input.push_back({Action::down, 100, 18,50});
        move(170,190);
        move(420,366);
        move(battle_width-179, battle_height-66);
        input.push_back({Action::up, 350, battle_width-179, battle_height-66});
        key(SDL_SCANCODE_D, 600);
        input.push_back({Action::deployed, 400});
        key(SDL_SCANCODE_H, 750);
        click(battle_width-59,177);
        input.push_back({Action::aim, 360});
        input.push_back({Action::sell, 750});
        move(540,424);
        input.push_back({Action::score, 5500});
        button(264, 1745);
        input.push_back({Action::returned, 500});
        button(258, 1472);
        button(256, 1670);
        button(226, 1006);
        button(288, 1454);
    }

    [[noreturn]] void fail(const char* what)
    {
        std::fprintf(stderr, "ra2: skirmish test failed at step %zu, dialog=%d, frame=%d (%s)\n",
                     next, dialog, Frame, what);
        if (GameActive && TacticalActive && PlayerPtr)
            std::fprintf(stderr, "ra2: selected=%d units=%d buildings=%d sell=%d defeated=%d\n",
                         CurrentObject.Count(), PlayerPtr->CurUnits, PlayerPtr->CurBuildings,
                         int(Map.IsSellMode), int(PlayerPtr->IsDefeated));
        // The callback is inside the game's message pump. Process shutdown
        // must not run static destructors while its locks are still held.
        std::fflush(nullptr);
        std::_Exit(1);
    }

    bool readback(const char* label, int expected_width = 800, int expected_height = 600)
    {
        int w = 0, h = 0;
        std::vector<unsigned short> data;
        if (!ra2::window::capture_frame(data, w, h)) return false;
        unsigned colors[65536/32]{};
        int unique = 0;
        for (auto color : data) {
            const unsigned bit = 1u << (color % 32);
            auto& bits = colors[color / 32];
            if (!(bits & bit)) ++unique;
            bits |= bit;
        }
        std::printf("ra2: %s Metal frame %dx%d colors=%d\n", label, w, h, unique);
        return unique > 32 && w == expected_width && h == expected_height;
    }

    bool mouse(SDL_EventType type, int x, int y)
    {
        SDL_Event e{};
        e.type = type;
        int n = 0;
        auto** windows = SDL_GetWindows(&n);
        const auto id = n == 1 && windows ? SDL_GetWindowID(windows[0]) : 0;
        SDL_free(windows);
        if (!id) return false;
        if (type == SDL_EVENT_MOUSE_MOTION) {
            e.motion.windowID = id;
            if (!ra2::window::to_window(x,y,&e.motion.x,&e.motion.y)) return false;
        } else {
            e.button.windowID = id;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.clicks = 1;
            if (!ra2::window::to_window(x,y,&e.button.x,&e.button.y)) return false;
        }
        return SDL_PushEvent(&e);
    }

    void advance()
    {
        const auto now = SDL_GetTicks();
        const auto top = WS_Top_Window_ID();
        if (top != dialog) {
            dialog = top;
            button_ready = 0;
            std::printf("ra2: %llu ms, dialog=%d frame=%d step=%zu\n",
                        static_cast<unsigned long long>(now), dialog, Frame, next);
            if (clicked && !left && !WS_Find_Dialog(264)) left = now;
            due = std::max(due, now + 450);
        }
        if (now > deadline) fail("timeout");
        if (done || now < due) return;
        auto [action, delay, a, b] = input[next];
        switch (action) {
        case Action::ready:
            if (dialog != a || !WS_Find_Dialog(a)) return;
            break;
        case Action::button: {
            auto handle = WS_Find_Dialog(a);
            if (dialog != a || !handle || !IsWindowVisible(handle) || !IsWindowEnabled(handle)) {
                button_ready = 0;
                return;
            }
            auto control = GetDlgItem(handle,b);
            RECT r{};
            if (!control || !IsWindowVisible(control) || !IsWindowEnabled(control) || !GetWindowRect(control,&r)) {
                button_ready = 0;
                return;
            }
            // Setup processes timers while it builds the map list, before it
            // clears old input. Let this control survive the opening animation.
            if (a == 258 && (b == 1450 || b == 1559)) {
                if (!button_ready) button_ready = now;
                if (now - button_ready < (ra2::gpu::verifying() ? 1400u : 300u)) return;
            }
            button_ready = 0;
            POINT p{(r.left+r.right)/2,(r.top+r.bottom)/2};
            if (a == 181) {
                measure_pointer("pause");
                paused_frame = Frame;
                if (!readback("pause", battle_width, battle_height)) fail("pause readback");
            }
            if (a == 264) {
                measuring = false;
                measure_score();
                if (!readback("score")) fail("score readback");
                clicked = SDL_GetTicks();
            }
            if (!ScreenToClient(MainWindow,&p) || !ra2::events::push_click(p)) fail("button");
            break;
        }
        case Action::click:
            if (!ra2::events::push_click(POINT{a,b})) fail("click");
            break;
        case Action::key:
            if (a == SDL_SCANCODE_D && GameActive)
                std::printf("ra2: deploying selection=%d frame=%d\n", CurrentObject.Count(), Frame);
            if (!ra2::events::push_key(SDL_Scancode(a))) fail("key");
            break;
        case Action::move:
            if (!mouse(SDL_EVENT_MOUSE_MOTION,a,b)) fail("move");
            break;
        case Action::down:
            if (!mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,a,b)) fail("drag start");
            break;
        case Action::up:
            if (!mouse(SDL_EVENT_MOUSE_BUTTON_UP,a,b)) fail("drag end");
            break;
        case Action::playing:
            if (!GameActive || !ScenarioActive || !TacticalActive || !PlayerPtr || Frame < 15) return;
            std::printf("ra2: battle %s frame=%d, AI players=%d\n", Scen->ScenarioName,Frame,int(Session.Options.AIPlayers));
            if (!readback("battle", battle_width, battle_height)) fail("battle readback");
            break;
        case Action::paused:
            if (dialog != 181 || !WS_Find_Dialog(181)) return;
            pointer_sweep(60);
            break;
        case Action::resumed:
            if (dialog || WS_Find_Dialog(181) || !TacticalActive || Frame <= paused_frame) return;
            std::printf("ra2: skirmish resumed from frame %d at %d\n", paused_frame, Frame);
            break;
        case Action::deployed:
            if (!PlayerPtr || PlayerPtr->CurBuildings != 1 || PlayerPtr->Buildings.Count() != 1) return;
            // Verify mode waits for each GPU comparison. The construction
            // animation progresses in game frames, not wall-clock time.
            if (!PlayerPtr->Buildings[0] || !PlayerPtr->Buildings[0]->Can_Demolish()) return;
            std::printf("ra2: construction yard sellable frame=%d\n", Frame);
            break;
        case Action::aim: {
            if (!PlayerPtr || !TacticalMap || !Map.IsSellMode || PlayerPtr->Buildings.Count() != 1) return;
            auto* site = PlayerPtr->Buildings[0];
            Point2D point;
            if (!site || site->IsInLimbo || !TacticalMap->Coord_To_Pixel(site->Center_Coord(),point)) return;
            yard = {point.X + TacticalRect.X, point.Y + TacticalRect.Y};
            if (point.X < 0 || point.Y < 0 || point.X >= TacticalRect.Width || point.Y >= TacticalRect.Height)
                fail("construction yard outside view");
            std::printf("ra2: selling yard at %d,%d frame=%d\n", int(yard.x), int(yard.y), Frame);
            if (!mouse(SDL_EVENT_MOUSE_MOTION, yard.x, yard.y)) fail("aim at yard");
            break;
        }
        case Action::sell:
            if (!Map.IsSellMode || !ra2::events::push_click(yard)) fail("sell yard");
            break;
        case Action::score:
            if (dialog != 264 || !WS_Find_Dialog(264)) return;
            if (Session.NumScores != players) fail("unexpected score rows");
            std::printf("ra2: score rows=%d\n",Session.NumScores);
            score_start = ra2::gpu::stats();
            measuring = true;
            if (sweep) pointer_sweep(score_moves);
            break;
        case Action::returned:
            if (dialog != 258 || WS_Find_Dialog(264)) return;
            if (!left || !clicked) fail("score did not close");
            std::printf("ra2: Continue to score closed=%llu ms, setup=%llu ms\n",
                        static_cast<unsigned long long>(left-clicked),static_cast<unsigned long long>(now-clicked));
            if (!readback("setup")) fail("setup readback");
            break;
        }
        ++next;
        done = next == input.size();
        due = now + delay;
        deadline = now + (action == Action::button && b == 1559 ? 70000 : 31000);
        if (!done && input[next].action == Action::playing) deadline = now + 70000;
        if (!done && ra2::gpu::verifying() &&
            (input[next].action == Action::deployed || input[next].action == Action::score))
            deadline = now + 180000;
    }

    static void CALLBACK dispatch(HWND, UINT, UINT_PTR id, DWORD)
    {
        auto& test = *reinterpret_cast<Test*>(id);
        if (test.busy) return;
        test.busy = true;
        test.advance();
        test.busy = false;
    }
};
}

void test_pointer_motion() { sweep = true; }

void test_skirmish_size(int width, int height)
{
    battle_width = width;
    battle_height = height;
}

int test_skirmish(int players)
{
    // Only reached in the temporary test profile. Keep the shell at 800x600
    // and let the regular scenario loader perform both display mode changes.
    Options.ScreenWidth = battle_width;
    Options.ScreenHeight = battle_height;
    Test test(players);
    test.deadline = SDL_GetTicks() + 35000;
    const auto timer = SetTimer(MainWindow,reinterpret_cast<UINT_PTR>(&test),35,Test::dispatch);
    if (!timer) return 1;
    ra2::window::set_present_probe(Test::present, &test);
    Run_Original_Menu();
    ra2::window::set_present_probe(nullptr, nullptr);
    KillTimer(MainWindow,timer);
    if (!test.done) return 1;
    std::printf("ra2: %d-player skirmish test OK\n",players);
    return 0;
}
