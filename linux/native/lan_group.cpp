// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "ipxmgr.h"
#include "msgloop.h"
#include "session.h"
#include "lan_lobby.h"
#include "lan_names.h"
#include "lan_rules.h"
#include "lan_mission_test.h"

namespace ra2::game {
const char* LanSeats::label() const
{
    constexpr const char* labels[] = {"HOST / RED", "JOIN / BLUE", "JOIN / GREEN", "JOIN / YELLOW",
                                      "JOIN / ORANGE", "JOIN / PINK", "JOIN / CYAN", "JOIN / PURPLE"};
    return labels[local];
}

const char* LanSeats::name(int seat) const
{
    constexpr const char* names[] = {"Red", "Blue", "Green", "Yellow", "Orange", "Pink", "Cyan", "Purple"};
    return total() == 2 ? (seat ? "Guest" : "Host") : names[seat];
}

const wchar_t* LanSeats::wide(int seat) const
{
    constexpr const wchar_t* names[] = {L"Red", L"Blue", L"Green", L"Yellow", L"Orange", L"Pink", L"Cyan", L"Purple"};
    return total() == 2 ? (seat ? L"Guest" : L"Host") : names[seat];
}

LanSeats LanSeats::read(bool host, bool bases)
{
    LanSeats result{2, host ? 0 : 1};
    const char* count = std::getenv("RA2_TRIAL_PLAYERS");
    if (!bases || !count || !std::strcmp(count, "2")) return result;
    const char* seat = std::getenv("RA2_TRIAL_SEAT");
    const char* computers = std::getenv("RA2_TRIAL_COMPUTERS");
    if (*count < '3' || *count > '8' || count[1] ||
        (computers && (*computers < '0' || *computers > '6' || computers[1]))) return {0, 0};
    const int bots = computers ? *computers - '0' : 0;
    const int humans = *count - '0' - bots;
    if (humans < 2 || !seat || *seat < '1' || *seat > '0' + humans ||
        seat[1] || host != (*seat == '1')) return {0, 0};
    return {humans, *seat - '1', bots};
}

namespace {
struct Timing {
    Timing() { Ipx.Save_Timing(); Ipx.Set_External_Timing(TIMER_SECOND / 5, unsigned(-1), TIMER_SECOND * 4); }
    ~Timing() { Ipx.Restore_Timing(); }
};
}

bool group_lobby(LanLobby& ui, unsigned map, unsigned rules, unsigned long long deadline, bool (*cancel)())
{
    const auto seats = ui.seats;
    const auto host = seats.local == 0;
    std::strcpy(Session.Handle, seats.name(seats.local));
    std::memcpy(Session.GameName, L"Red", sizeof(L"Red"));
    Session.NetOpen = false;
    Session.NetStealth = false;
    if (host || ui.test("lost-host")) {
        std::puts(host ? "ready" : "ra2: waiting for host");
        std::fflush(stdout);
    }

    Timing timing;
    unsigned present = 1u << seats.local, ready = present;
    const unsigned everyone = (1u << seats.count) - 1;
    GlobalPacketType hello{};
    std::strcpy(hello.Name, Session.Handle);
    hello.Command = NET_QUERY_GAME;
    hello.PlayerInfo.BuildNumber = group_version;
    hello.PlayerInfo.MinVersion = map;
    hello.PlayerInfo.MaxVersion = rules;
    // The low byte always holds the seat. Five to eight players use
    // the other 24 bits for teams, leaving the full start word intact.
    // Smaller games keep starts and the original team byte in Slot.
    // Only team 4 needs extra bits in the previously unused NameCRC.
    const auto teams = team_code();
    const bool large = seats.total() > 4;
    if (large) {
        hello.PlayerInfo.Slot = int(unsigned(seats.local) | (teams << 8));
        hello.PlayerInfo.NameCRC = unsigned(ui.starts());
    } else {
        hello.PlayerInfo.Slot = int(unsigned(seats.local) | (unsigned(ui.starts()) << 8) | ((teams & 0xffu) << 24));
        hello.PlayerInfo.NameCRC = teams >> 16;
    }
    hello.PlayerInfo.Color = seats.local;
    hello.PlayerInfo.House = seats.country(seats.local);
    hello.PlayerInfo.Flag = ui.options() | (seats.population() << 24);
    put_lan_name(hello, ui.display_names[seats.local]);
    SetWindowTextA(MainWindow, i18n::translate("WAITING FOR PLAYERS"));
    ui.show_seats(present);
    auto address = [&](int seat) -> IPXAddressClass& { return Session.Players[seats.index(seat)]->Address; };
    auto flush = [&](Uint64 until, bool closing = false) {
        while (Ipx.Global_Num_Send() && SDL_GetTicks() < until && (closing || !cancel())) {
            if (!Ipx.Service()) return false;
            Windows_Message_Handler();
            SDL_Delay(4);
        }
        return !Ipx.Global_Num_Send() && (closing || !cancel());
    };
    auto reject = [&](LanNotice reason, IPXAddressClass* extra) {
        ui.notice = reason;
        GlobalPacketType reply{};
        reply.Command = NET_REJECT_JOIN;
        std::strcpy(reply.Name, "Group");
        reply.Reject.Why = int(reason);
        if (extra) Ipx.Send_Global_Message(&reply, sizeof(reply), 1, extra);
        for (int i = 1; i < seats.count; ++i) {
            const int id = seats.seat(i);
            if ((present & (1u << id)) && (!extra || address(id) != *extra))
                Ipx.Send_Global_Message(&reply, sizeof(reply), 1, &address(id));
        }
        Ipx.Service();
        flush(SDL_GetTicks() + 500, ui.cancelled());
        return false;
    };

    constexpr Uint64 announce_ms = 250, silent_ms = 20 * announce_ms;
    // While a guest switches from the rules query to its actual game,
    // other guests must not get the same seat. Never count a query as a
    // joined player. A cancelled load releases its offer on timeout.
    struct Offer {
        IPXAddressClass peer;
        Uint32 attempt = 0;
        Uint64 until = 0;
    } offers[8];
    Uint64 next = 0, last_seen[8]{};
    auto reopen = [&](int seat, bool expired) {
        // A replacement can use a different address. All participants need
        // to learn that address before the host accepts another READY.
        present &= ~(1u << seat);
        ready = 1u << seats.local;
        ui.display_names[seat].clear();
        ui.show_seats(present);
        next = 0;
        if (ui.self_test()) {
            std::printf("ra2: %s seat %d in the lobby\n", expired ? "expired" : "reopened", seat + 1);
            std::fflush(stdout);
        }
    };
    while (!cancel()) {
        const auto now = SDL_GetTicks();
        if (!ui.tick(now < deadline ? unsigned(deadline - now) : 0)) return false;
        Windows_Message_Handler();
        if (cancel()) break;
        if (!Ipx.Service()) return false;
        // Every player must learn every other address before the host can
        // start the original IPX game. Keep announcing until the GO message.
        if (now >= next) {
            hello.Command = present == everyone ? NET_READY_TO_GO : NET_QUERY_GAME;
            if (!Ipx.Send_Global_Message(&hello, sizeof(hello))) return false;
            next = now + announce_ms;
        }
        GlobalPacketType msg{};
        int size = 0;
        unsigned short product = 0;
        IPXAddressClass peer;
        if (!Ipx.Get_Global_Message(&msg, &size, &peer, &product)) {
            // Drain queued announcements first. A guest may start before the
            // host. Only time out a host already seen in this lobby.
            if (!host && (present & 1u) && now - last_seen[0] >= silent_ms) {
                ui.notice = LanNotice::disconnected;
                return false;
            }
            // Other guests can still be replaced in a partly filled lobby.
            if (seats.count > 2) {
                for (int id = 1; id < seats.count; ++id) {
                    if (id != seats.local && (present & (1u << id)) && now - last_seen[id] >= silent_ms)
                        reopen(id, true);
                }
            }
            SDL_Delay(4);
            continue;
        }
        if (size != sizeof(msg) || product != IPXGlobalConnClass::COMMAND_AND_CONQUER4 || peer.Is_Broadcast()) continue;
        if (msg.Command == NET_PUB_GAMEOPT) {
            if (host) {
                Uint32 attempt = 0;
                std::memcpy(&attempt, msg.Options.Buf + 1, sizeof(attempt));
                unsigned taken = present;
                for (int id = 1; id < seats.count; ++id) {
                    const unsigned bit = 1u << id;
                    auto& offer = offers[id];
                    if (present & bit) {
                        if (address(id) == peer) taken &= ~bit;
                    } else if (now < offer.until && (offer.peer != peer || offer.attempt != attempt)) {
                        taken |= bit;
                    }
                }
                const auto number = answer_lan_rules(msg, peer, taken);
                if (number >= 2 && number <= unsigned(seats.count) && !(present & (1u << (number - 1))))
                    offers[number - 1] = {peer, attempt, now + silent_ms};
            }
            continue;
        }
        if (msg.Command == NET_QUERY_GAME && msg.PlayerInfo.BuildNumber == pair_version)
            return reject(LanNotice::players, &peer);
        if (msg.Command == NET_REJECT_JOIN && !std::strncmp(msg.Name, "Group", sizeof(msg.Name))) {
            const int why = msg.Reject.Why;
            const bool known = why >= int(LanNotice::mode) && why <= int(LanNotice::tech_sites) &&
                               why != int(LanNotice::serial) && why != int(LanNotice::save) &&
                               why != int(LanNotice::addresses);
            ui.notice = known ? LanNotice(why) : LanNotice::settings;
            return false;
        }
        if (msg.Command == NET_SIGN_OFF && msg.PlayerInfo.BuildNumber == group_version) {
            const int seat = msg.PlayerInfo.Slot & 0xff;
            if (seat && seat < seats.count && seat != seats.local &&
                (present & (1u << seat)) && address(seat) == peer) {
                reopen(seat, false);
            }
            continue;
        }
        if ((msg.Command != NET_QUERY_GAME && msg.Command != NET_READY_TO_GO && msg.Command != NET_GO) ||
            msg.PlayerInfo.BuildNumber != group_version) continue;
        const int seat = msg.PlayerInfo.Slot & 0xff;
        const int starts = large ? int(msg.PlayerInfo.NameCRC) : int(unsigned(msg.PlayerInfo.Slot) >> 8) & 0xffff;
        if ((msg.PlayerInfo.Flag >> 24) != seats.population())
            return reject(LanNotice::players, &peer);
        const unsigned slot = unsigned(msg.PlayerInfo.Slot);
        const bool same_teams = large ? (slot >> 8) == teams :
            (slot >> 24) == (teams & 0xffu) && msg.PlayerInfo.NameCRC == (teams >> 16);
        if (!same_teams) return reject(LanNotice::teams, &peer);
        if (seat >= seats.count || seat == seats.local || msg.PlayerInfo.Color != seat ||
            msg.PlayerInfo.House != seats.country(seat) || std::strncmp(msg.Name, seats.name(seat), sizeof(msg.Name)))
            return reject(LanNotice::seat, &peer);
        if (msg.PlayerInfo.MinVersion != map || msg.PlayerInfo.MaxVersion != rules)
            return reject(ui.mismatch(msg.PlayerInfo.Flag, starts, msg.PlayerInfo.MinVersion != map), &peer);
        const unsigned bit = 1u << seat;
        if ((present & bit) && address(seat) != peer) return reject(LanNotice::seat, &peer);
        if (!(present & bit)) {
            for (int i = 1; i < seats.count; ++i) {
                const int id = seats.seat(i);
                if ((present & (1u << id)) && address(id) == peer) return reject(LanNotice::seat, &peer);
            }
            // Ignore any old READY packets received while this seat was empty.
            if (last_seen[seat]) ready = 1u << seats.local;
            offers[seat].until = 0;
            present |= bit;
            address(seat) = peer;
            ui.display_names[seat] = read_lan_name(msg);
            if ((host && ui.self_test()) || (seat == 0 && ui.test("lost-host"))) {
                std::printf("ra2: seat %d joined the lobby\n", seat + 1);
                std::fflush(stdout);
            }
            ui.show_seats(present);
            next = 0;
        }
        last_seen[seat] = now;
        if (msg.Command == NET_READY_TO_GO) ready |= bit;
        if (present != everyone) continue;
        if (!host && seat == 0 && msg.Command == NET_GO) return true;
        if (host && ready == everyone) {
            hello.Command = NET_GO;
            for (int i = 1; i < seats.count; ++i)
                if (!Ipx.Send_Global_Message(&hello, sizeof(hello), 1, &address(i))) return false;
            return flush(SDL_GetTicks() + 2400);
        }
    }
    if (ui.cancelled()) {
        // Once all participants are known, GO may already be in flight.
        // Cancel the whole match in that case, or if the host leaves.
        if (host || present == everyone) return reject(LanNotice::left, nullptr);
        hello.Command = NET_SIGN_OFF;
        Ipx.Send_Global_Message(&hello, sizeof(hello));
        for (int id = 0; id < seats.count; ++id)
            if (id != seats.local && (present & (1u << id)))
                Ipx.Send_Global_Message(&hello, sizeof(hello), 1, &address(id));
        Ipx.Service();
        flush(SDL_GetTicks() + 500, true);
        return false;
    }
    // All players can reach the host yet miss each other's announcements.
    // This is a local timeout hint, never a rejection sent to the guests.
    if (host && seats.count > 2 && present == everyone && ready != everyone)
        ui.notice = LanNotice::addresses;
    else
        ui.notice = present == (1u << seats.local) ? LanNotice::missing : LanNotice::incomplete;
    return false;
}
} // namespace ra2::game
