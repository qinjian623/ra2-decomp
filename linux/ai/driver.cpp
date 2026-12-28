// SPDX-License-Identifier: GPL-3.0-or-later
#include "driver.h"
#include "duel.h"
#include "orders.h"
#include "vision.h"
#include "../native/base_mission_test.h"
#include "../native/lan_mission_test.h"
#include <algorithm>
#include <charconv>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include "always.h"
#include "ra2_ddraw.h"
#include "globals.h"
#include "geometry.h"
#include "_rect.h"
#include "_tactica.h"
#include "event.h"
#include "house.h"
#include "queue.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"

extern void (*TrialGroundFrame)();

namespace ra2::ai {
namespace {
// This particular ground exercise has no drawing-dependent beam or trail
// effects. Keep the radar update and discard the unused tactical drawing work.
void skip_ground_pixels()
{
    auto& view = *TacticalMap;
    view.Reset_Dirty_Rectangles();
    view.CellRedrawCount = view.SelectableCount = 0;
    view.LastTacticalCoord = view.TacticalCoord;
    view.LastTacPixelX = view.TacPixelX;
    view.LastTacPixelY = view.TacPixelY;
    view.IsFirstRender = view.IsToRedraw = false;
}

// The trial bootstrap also writes progress messages. Only these framed lines
// form the response stream. Actions are separate tab-delimited fields.
void reply(const std::string& data)
{
    std::cout << "\n@RA2 " << data << std::endl;
}

bool number(std::string_view text, int& value)
{
    if (text.empty() || text[0] < '0' || text[0] > '9') return false;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

const char* outcome()
{
    if (PlayerAborts || PlayerRestarts) return "aborted";
    // In this two-seat trial MPlayer_Defeated changes the local player to
    // spectator immediately. The score dialog flags can lag by many ticks.
    const bool won = PlayerWins || Houses[1 - PlayerPtr->HeapID]->IsDefeated;
    const bool lost = PlayerLoses || PlayerPtr->IsDefeated;
    if (won && lost) return "draw";
    if (won) return "victory";
    if (lost) return "defeat";
    return nullptr;
}

// A paired reset leaves the current mission so both sets of human seats
// are destroyed. Keep the pending request until the new scenario is ready.
struct Round {
    int link = -1;
    int seed = 12345;
    int pending = -1;
};

template<bool Labels> int play(Round& round)
{
    const int link = round.link;
    if (Session.MaxPlayers != 2 || !Scen->Special.IsFogOfWar || unsigned(PlayerPtr->HeapID) > 1) {
        std::cerr << "ra2: bot expects the two-player ground trial with fog\n";
        return 1;
    }
    // Bootstrap needs a primary surface, but the training loop has no user
    // display. Keep the surfaces and stop uploading frames to the SDL dummy.
    if (!ra2_ddraw_set_output(VisibleRect.Width, VisibleRect.Height, nullptr, nullptr, nullptr)) return 1;
    Vision vision;
    const char* result = nullptr;
    bool initial = true;
    std::string line;
    while (round.pending >= 0 || std::getline(std::cin, line)) {
        if (round.pending >= 0) {
            line = "reset " + std::to_string(round.pending);
            round.pending = -1;
        }
        if (line == "quit") break;
        if (line.size() > 8192) {
            reply(R"({"error":"request_too_large"})");
            continue;
        }
        const auto tab = line.find('\t');
        const std::string_view cmd(line.data(), tab == std::string::npos ? line.size() : tab);
        std::ostringstream out;
        int value, advanced = 0;
        if (cmd.substr(0, 6) == "reset " && tab == std::string::npos && number(cmd.substr(6), value)) {
            if (link >= 0 && (!initial || value != round.seed)) {
                round.pending = value;
                return 0;
            }
            if (!initial || value != round.seed) {
                // No commands or handles from an abandoned episode cross reset.
                DoList.Init();
                OutList.Init();
                Session.MultiplayerObserver = false;
                Session.SawGameCompletion = false;
                if (!reset_base_mission(nullptr, value)) {
                    std::cerr << "ra2: could not reset bot episode\n";
                    return 1;
                }
            }
            initial = false;
            result = nullptr;
            vision = Vision{};
            vision.refresh();
            out << "{\"geometry\":";
            vision.write_geometry(out);
            out << ",\"orders\":[";
        } else if (initial) {
            reply(R"({"error":"reset_required"})");
            continue;
        } else if (line == "world" || line == "world terrain") {
            if (Labels) vision.write_world(out, line == "world terrain");
            else out << R"({"error":"labels_disabled"})";
            reply(out.str());
            continue;
        } else if (line == "observe") {
            out << "{\"orders\":[";
        } else if (cmd.substr(0, 5) == "step " && number(cmd.substr(5), value) && value > 0 && value <= 4096) {
            if (result) {
                reply(R"({"error":"episode_finished"})");
                continue;
            }
            if (std::count(line.begin(), line.end(), '\t') > 64) {
                reply(R"({"error":"too_many_orders"})");
                continue;
            }
            out << "{\"orders\":[";
            for (auto pos = tab; pos != std::string::npos;) {
                const auto next = line.find('\t', pos + 1);
                if (pos != tab) out << ',';
                const char* error = issue(vision, line.substr(pos + 1, next - (pos + 1)));
                if (error) out << '"' << error << '"';
                else out << "null"; // Queued, not necessarily completed.
                pos = next;
            }
            for (int t = 0; t < value; ++t) {
                const int before = Frame;
                TrialGroundFrame = skip_ground_pixels;
                bool running;
                bool synced = true;
                if (link >= 0) synced = paired_frame(link, value - t, running);
                else running = factory::step();
                TrialGroundFrame = nullptr;
                if (!synced) {
                    reply(R"({"error":"order_exchange_failed"})");
                    return 1;
                }
                // Main_Loop may set the result without incrementing Frame.
                advanced += int(Frame) - before;
                vision.refresh();
                result = outcome();
                if (result || !running) {
                    if (!result) result = "aborted";
                    break;
                }
                if (Frame != before + 1) {
                    std::cerr << "ra2: no forward progress in bot trial\n";
                    return 1;
                }
            }
        } else {
            reply(R"({"error":"invalid_request"})");
            continue;
        }
        if (link >= 0 && line != "observe") {
            if (const char* error = check_position(link, vision)) {
                reply(std::string("{\"error\":\"") + error + "\"}");
                return 1;
            }
        }
        out << "],\"advanced\":" << advanced << ",\"result\":\"" << (result ? result : "running")
            << "\",\"obs\":";
        vision.write(out);
        out << ",\"production\":";
        write_production(out);
        out << '}';
        reply(out.str());
    }
    return 0;
}
} // namespace

int run_pair(bool labels, const char* seat, const char* descriptor, const char* seed)
{
    int side, link, value;
    if (!number(seat, side) || side > 1 || !number(seed, value) ||
        !number(descriptor, link) || !private_link(link)) return 64;
    Round round{link, value};
    for (;;) {
        const int result = run_local_duel(!side, round.seed, [&] {
            return labels ? play<true>(round) : play<false>(round);
        });
        if (result || round.pending < 0) return result;
        round.seed = round.pending;
    }
}

int run(bool labels)
{
    if (labels) return run_base_mission([] { Round round; return play<true>(round); });
    return run_base_mission([] { Round round; return play<false>(round); });
}
} // namespace ra2::ai
