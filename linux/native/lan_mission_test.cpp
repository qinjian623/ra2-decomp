// SPDX-License-Identifier: GPL-3.0-or-later
// Use the original skirmish AI or the original LAN queue on the same scout map.
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "ccfile.h"
#include "ccini.h"
#include "_rules.h"
#include "rules.h"
#include "multiplayer.h"
#include "house.h"
#include "houstype.h"
#include "builtype.h"
#include "goptions.h"
#include "mainloop.h"
#include "scenario.h"
#include "saveload.h"
#include "session.h"
#include "tactical.h"
#include "unit.h"
#include "window.h"
#include "event.h"
#include "queue.h"
#include "input_events.h"
#include "command.h"
#include "_command.h"
#include "index.h"
#include "conquer.h"
#include "ipxmgr.h"
#include "nullmgr.h"
#include "nulldlg.h"
#include "connection_port.h"
#include "../net/closing_message.h"
#include "wspipx.h"
#include "_keyboar.h"
#include "keyboard.h"
#include "msgloop.h"
#include "scheme.h"
#include "lan_mission_test.h"
#include "lan_lobby.h"
#include "lan_names.h"
#include "engine_skirmish.h"
#include "lan_rules.h"
#include "lan_save.h"
#include "factory_session.h"
#include "base_mission_test.h"

extern bool SpeedControlEnabled;
extern bool (*Cancel_Lan_Wait)();

void Init_Commands();
void Init_Game_Modes();
bool Init_Network();
void Shutdown_Network();
bool Process_Global_Packet(GlobalPacketType *, IPXAddressClass *);
extern unsigned int GameCRC;

namespace ra2::game {
namespace {
// Separate names and an independent revision keep a query out of the
// player join protocol, even if an older lobby shares this IPX port.
constexpr char rules_request[] = "GetRules1", rules_reply[] = "Rules1", seat_busy[] = "SeatBusy1";
constexpr int rule_digits = 40;

bool valid_rules(const char* value)
{
    if (!value) return false;
    for (int i = 0; i < rule_digits; ++i)
        if (value[i] < '0' || value[i] > '9') return false;
    return value[rule_digits] == '\0';
}

// The ordinary IPX driver dispatches FD_READ and FD_WRITE via a window.
// This short-lived process has no window. Poll the same nonblocking Linux
// IPX socket and let the original handlers move data through the queues.
struct RulesIPX final : IPXInterfaceClass {
    bool Start_Listening() override { return Socket != INVALID_SOCKET; }

    LanNotice request()
    {
        GlobalPacketType query{};
        query.Command = NET_PUB_GAMEOPT;
        std::snprintf(query.Name, sizeof(query.Name), "%s", rules_request);
        // Zero is the original rules-only request. Older hosts ignore this byte.
        const char* seat = std::getenv("RA2_TRIAL_REQUEST_SEAT");
        if (seat && *seat >= '2' && *seat <= '8' && !seat[1]) {
            query.Options.Buf[0] = *seat - '0';
            // A new local process can reuse the query socket's address
            // before the first player finishes loading the game.
            const Uint32 attempt = Uint32(SDL_GetPerformanceCounter());
            std::memcpy(query.Options.Buf + 1, &attempt, sizeof(attempt));
        }
        const auto until = SDL_GetTicks() + 3600;
        Uint64 next = 0;
        while (SDL_GetTicks() < until) {
            const auto now = SDL_GetTicks();
            if (now >= next) {
                if (!Ipx.Send_Global_Message(&query, sizeof(query))) return LanNotice::unavailable;
                next = now + 300;
            }
            Message_Handler(nullptr, WM_IPXASYNCEVENT, 0, FD_READ);
            if (!Ipx.Service()) return LanNotice::unavailable;
            Message_Handler(nullptr, WM_IPXASYNCEVENT, 0, FD_WRITE);

            GlobalPacketType reply{};
            IPXAddressClass peer;
            int size = 0;
            unsigned short product = 0;
            if (Ipx.Get_Global_Message(&reply, &size, &peer, &product) &&
                size == sizeof(reply) && product == IPXGlobalConnClass::COMMAND_AND_CONQUER4 &&
                !peer.Is_Broadcast() && reply.Command == NET_PUB_GAMEOPT) {
                if (query.Options.Buf[0] && reply.Options.Buf[0] == query.Options.Buf[0] &&
                    !std::strncmp(reply.Name, seat_busy, sizeof(reply.Name)))
                    return LanNotice::seat;
                if (!std::strncmp(reply.Name, rules_reply, sizeof(reply.Name)) && valid_rules(reply.Options.Buf)) {
                    std::printf("ra2-rules %s\n", reply.Options.Buf);
                    return LanNotice::none;
                }
            }
            SDL_Delay(8);
        }
        return LanNotice::missing;
    }
};
}

int request_lan_rules(unsigned port)
{
    if (PacketTransport || !Ipx.Is_IPX()) return int(LanNotice::unavailable);
    // WinsockInterfaceClass checks the keyboard while servicing its queues.
    KeyboardClass keyboard;
    auto* previous = Keyboard;
    Keyboard = &keyboard;
    const auto type = Session.Type;
    Session.Type = GAME_IPX;
    auto* transport = new RulesIPX;
    PacketTransport = transport;
    Ipx.Set_Socket(htons(static_cast<unsigned short>(port)));
    const auto result = Init_Network() ? transport->request() : LanNotice::unavailable;
    Shutdown_Network();
    Session.Type = type;
    Keyboard = previous;
    return int(result);
}

unsigned answer_lan_rules(const GlobalPacketType& message, IPXAddressClass& peer, unsigned taken)
{
    if (Session.Type != GAME_IPX || std::strncmp(message.Name, rules_request, sizeof(message.Name))) return 0;
    const auto* value = std::getenv("RA2_TRIAL_HOST_RULES");
    if (!valid_rules(value)) return 0;
    GlobalPacketType reply{};
    reply.Command = NET_PUB_GAMEOPT;
    const unsigned seat = static_cast<unsigned char>(message.Options.Buf[0]);
    const bool busy = seat >= 2 && seat <= 8 && (taken & (1u << (seat - 1)));
    if (busy) {
        // This guest alone needs to choose another seat. NET_REJECT_JOIN
        // would end the lobby for players already waiting in it.
        std::snprintf(reply.Name, sizeof(reply.Name), "%s", seat_busy);
        reply.Options.Buf[0] = message.Options.Buf[0];
    } else {
        std::snprintf(reply.Name, sizeof(reply.Name), "%s", rules_reply);
        std::snprintf(reply.Options.Buf, sizeof(reply.Options.Buf), "%s", value);
    }
    // The requester retries on loss and closes its socket before joining.
    // Do not leave a pending reliable packet in the host's game queue.
    if (!Ipx.Send_Global_Message(&reply, sizeof(reply), 0, &peer)) return 0;
    return busy ? 0 : seat;
}
} // namespace ra2::game

unsigned ra2::game::team_code()
{
    if (!RuleINI) return 0;
    const auto extended = unsigned(RuleINI->Get_Int("LinuxTrial", "TeamsExtended", 0));
    if (extended) return extended & 0xffffffu;
    return unsigned(RuleINI->Get_Int("LinuxTrial", "Teams", 0)) & 0xffffu;
}

static unsigned computer_levels()
{
    return RuleINI ? unsigned(RuleINI->Get_Int("MultiplayerDialogSettings", "AILevels", 0)) : 0;
}

// The engine places humans first. AI slot zero starts immediately
// after the last human, even when a client is playing a different seat.
bool ra2::game::configure_computers(int first, int side)
{
    if (first < 1 || first > Session.MaxPlayers || Session.MaxPlayers > MAX_PLAYERS) return false;
    if (Rule->AIDifficultyStruct < 0 || Rule->AIDifficultyStruct >= DIFF_COUNT) return false;
    Session.Options.AIPlayers = Session.MaxPlayers - first;
    Session.Options.AIDifficulty = DiffType(Rule->AIDifficultyStruct);
    auto& ai = Session.Options.AISlots;
    const auto levels = computer_levels();
    if (levels >> (2 * Session.Options.AIPlayers)) return false;
    const auto teams = team_code();
    for (int i = 0; i < Session.Options.AIPlayers; ++i) {
        const int seat = first + i;
        const int color = seat == 1 ? 1 - side : seat;
        ai.Colors[i] = color;
        ai.Countries[i] = color % 2;
        ai.Starts[i] = seat;
        // 0 inherits the common level. The original AI handicaps run in
        // reverse order: DIFF_EASY (0) gives the computer the largest bonus.
        const int value = int((levels >> (2 * i)) & 3u);
        ai.Difficulties[i] = value ? 3 - value : int(Session.Options.AIDifficulty);
        ai.Allies[i] = team_at(teams, seat);
    }
    return true;
}

// Check the engine's actual Assign_Handicap results, including restored
// houses. Do not reapply a handicap here: it would restart each AI's timer.
static bool check_computer_levels(int first, bool loaded)
{
    if (!computer_levels()) return true;
    for (int i = first; i < Session.MaxPlayers; ++i) {
        auto* house = Houses[i];
        if (!house || house->IsHuman || house->Difficulty != Session.Options.AISlots.Difficulties[i - first])
            return false;
        std::printf("ra2: %s AI seat %d, level %d, firepower %.2f, build time %.2f, credits %d\n",
                    loaded ? "restored" : "starting", i + 1, int(house->Difficulty), house->FirepowerBias,
                    house->BuildSpeedBias, int(house->Available_Money()));
    }
    return true;
}

static bool check_teams(bool loaded)
{
    using namespace ra2::game;
    const unsigned code = team_code();
    if (!code) return loaded || !Houses[1]->Is_Ally(Houses[0]);
    for (int i = 0; i < Session.MaxPlayers; ++i) {
        if (!Houses[i] || Houses[i]->StartingAllies != team_at(code, i)) return false;
        // Players can change alliances after the start. Load_Game restores
        // those changes. Only check the initial alliances on a new map.
        if (!loaded) for (int j = 0; j < Session.MaxPlayers; ++j) {
            if (!Houses[j] || Houses[i]->Is_Ally(Houses[j]) != teamed(code, i, j)) return false;
        }
    }
    std::printf("ra2: %s teams", loaded ? "restored" : "starting");
    for (int i = 0; i < Session.MaxPlayers; ++i) std::printf(" %d", team_at(code, i) + 1);
    std::puts("");
    return true;
}

int preferred_skirmish_side()
{
    const char* side = std::getenv("RA2_TRIAL_SIDE");
    return side && !std::strcmp(side, "blue") ? 1 : 0;
}

bool sync_skirmish_sides(bool loaded)
{
    if (Session.Type != GAME_SKIRMISH || Session.Players.Count() != 1 || !Session.Players[0] ||
        Session.MaxPlayers < 2 || Session.MaxPlayers > MAX_PLAYERS || Session.Options.AIPlayers != Session.MaxPlayers - 1 ||
        Houses.Count() != Session.MaxPlayers + 2 || HouseTypes.Count() < 4 || !PlayerPtr ||
        PlayerPtr != Houses[0] || !PlayerPtr->IsPlayerControl) return false;
    if (ra2::trial::configured_battle()) {
        const auto& ai = Session.Options.AISlots;
        for (int i = 0; i < Session.MaxPlayers; ++i) {
            ra2::trial::StartSlot slot;
            if (!ra2::trial::start_slot(i, slot)) return false;
            auto* h = Houses[i];
            if (!h || h->Class != HouseTypes[slot.country] || h->Scheme != Session.Color_Index_To_Scheme(slot.color) ||
                (slot.start >= 0 && h->StartingPoint != slot.start)) return false;
            if (i && (h->IsHuman || ai.Countries[i-1] != slot.country || ai.Colors[i-1] != slot.color ||
                      ai.Starts[i-1] != slot.start)) return false;
            if (!i && loaded) {
                Session.PrefColor = slot.color;
                Session.Players[0]->Set_Color(slot.color);
                Session.Players[0]->Set_Country(slot.country);
                Session.Players[0]->Set_Start(slot.start);
            }
            std::printf("ra2: %s skirmish seat %d, country %d, color %d, start %d\n",
                        loaded ? "restored" : "starting", i+1, slot.country, slot.color, ra2::trial::start_point(i));
        }
        return check_teams(loaded) && check_computer_levels(1, loaded);
    }
    const int side = PlayerPtr->Class == HouseTypes[1] ? 1 : 0;
    const auto& ai = Session.Options.AISlots;
    if (!loaded && side != Session.PrefColor) return false;
    for (int i = 0; i < Session.MaxPlayers; ++i) {
        const int color = i < 2 ? (side ^ i) : i;
        const int country = color % 2;
        if (!Houses[i] || Houses[i]->Class != HouseTypes[country] || Houses[i]->StartingPoint != i ||
            Houses[i]->Scheme != Session.Color_Index_To_Scheme(color)) return false;
        if (i && (Houses[i]->IsHuman || ai.Countries[i-1] != country || ai.Colors[i-1] != color ||
                  ai.Starts[i-1] != i)) return false;
    }
    if (loaded) {
        // Load_Game restored the houses and AI slots. The local player
        // entry survives a load, so refresh it before a possible restart.
        Session.PrefColor = side;
        Session.Players[0]->Set_Country(side);
        Session.Players[0]->Set_Color(side);
    }
    return check_teams(loaded) && check_computer_levels(1, loaded);
}

namespace {
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "lan:%d frame %d: %s\n", __LINE__, Frame, #expr); return 1; } } while (false)

using Status = LanMissionStatus;
using ra2::game::LanLobby;
using ra2::game::LanSave;
using ra2::game::LanNotice;
using ra2::game::LanSeats;
Status status;
Uint64 deadline;

// Exercise the original IPX retransmission queues on generated maps only.
struct GroupLossTest final : IPXInterfaceClass {
    int burst = 0, lost = 0;
    void WriteTo(void* data, int size, void* address, int length,
                 bool alternate, bool flag, unsigned short port) override
    {
        constexpr int frames[] = {1, 55, 180, 320};
        if (burst < 4 && Frame >= frames[burst]) {
            if (++lost == 8) {
                std::printf("ra2: dropped 8 packets at %d\n", frames[burst]);
                ++burst;
                lost = 0;
            }
            return;
        }
        IPXInterfaceClass::WriteTo(data, size, address, length, alternate, flag, port);
    }
};

bool cancel_wait()
{
    if (!MainWindow || (LanLobby::get() && LanLobby::get()->cancelled())) status = Status::left;
    else if (SDL_GetTicks() >= deadline) status = Status::timeout;
    return status != Status::playing;
}

struct Mission {
    explicit Mission(GameType type)
    {
        Debug_Map = false;
        status = Status::playing;
        Session.Type = type;
        Init_Commands();
        SpeedControlEnabled = true;
        GameActive = true;
    }
    ~Mission()
    {
        Cancel_Lan_Wait = nullptr;
        if (Session.Is_In_Game()) Session.Pause();
        if (Session.Type == GAME_NULL_MODEM) Shutdown_Modem();
        if (PacketTransport) {
            while (Ipx.Num_Connections()) Ipx.Delete_Connection(Ipx.Connection_ID(0));
            Shutdown_Network();
        }
        for (int i = 0; i < Session.Players.Count(); ++i) delete Session.Players[i];
        Session.Players.Clear();
        Session.NetOpen = false;
        Session.MPGameMode = nullptr;
        Session.NumPlayers = 0;
        Session.Type = GAME_NORMAL;
        TacticalActive = ScenarioActive = GameActive = false;
        Clear_Scenario();
        HotkeyCommands.Clear();
        for (int i = 0; i < AllCommands.Count(); ++i) delete AllCommands[i];
        AllCommands.Clear();
    }
};

// Keep unrelated IPX games on the same local port out of this trial.
constexpr unsigned protocol = ra2::game::pair_version;

bool fingerprint(const char *path, unsigned &sum)
{
    CCFileClass file(path);
    if (!file.Open(FileClass::READ) || file.Size() <= 0) return false;
    sum = 2166136261u;
    unsigned char buffer[4096];
    int left = file.Size();
    while (left > 0) {
        int n = file.Read(buffer, left < int(sizeof(buffer)) ? left : int(sizeof(buffer)));
        if (n <= 0) return false;
        for (int i = 0; i < n; ++i) sum = (sum ^ buffer[i]) * 16777619u;
        left -= n;
    }
    return true;
}

bool lobby(bool host, bool interactive, bool bases, unsigned port, IPXAddressClass &peer)
{
    unsigned map = 0, rules = 0;
    if (!fingerprint("MISSION.MAP", map) || !fingerprint("RULESMD.INI", rules)) return false;
    if (auto* save = LanSave::current()) rules = save->rules(rules);
    // Only live players enter this lobby. Playback keeps the original names
    // even if the viewer has selected a nickname for the next match.
    auto* ui = LanLobby::get();
    if (ui) {
        const char* name = std::getenv("RA2_PLAYER_NAME");
        if (name && ra2::game::valid_player_name(name)) ui->display_names[ui->seats.local] = name;
    }
    if (ui && ui->seats.total() > 2) {
        deadline = SDL_GetTicks() + (ui->test("wait") ? 650 : ui->test("partial-mesh") ? 3000 : 60000);
        return ra2::game::group_lobby(*ui, map, rules, deadline, cancel_wait);
    }
    std::strcpy(Session.Handle, host ? "Host" : "Guest");
    std::memcpy(Session.GameName, L"Host", sizeof(L"Host"));
    Session.NetOpen = host;
    Session.NetStealth = false;
    if (interactive) {
        SetWindowTextA(MainWindow, ra2::i18n::translate(host ? "WAITING FOR BLUE" : "LOOKING FOR RED"));
    }
    if (host) {
        std::puts("ready");
        std::fflush(stdout);
    }
    if (Session.Type == GAME_NULL_MODEM) {
        if (!ui) return false;
        deadline = SDL_GetTicks() + (ui->test("wait") ? 650 : 60000);
        return ra2::game::serial_lobby(*ui, port, host, map, rules, deadline, cancel_wait);
    }
    // NET_ANSWER_GAME is acknowledged by the original global IPX channel.
    GlobalPacketType query{};
    query.Command = NET_QUERY_GAME;
    std::strcpy(query.Name, Session.Handle);
    if (ui) {
        query.PlayerInfo.Slot = ui->starts();
        query.PlayerInfo.Flag = ui->options();
        if (!host) ra2::game::put_lan_name(query, ui->display_names[1]);
    }
    query.PlayerInfo.BuildNumber = protocol;
    query.PlayerInfo.MinVersion = map;
    query.PlayerInfo.MaxVersion = rules;
    Uint64 next = 0;
    int announcements = ui ? 3 : 0;
    deadline = SDL_GetTicks() + (ui && ui->test("wait") ? 650 : interactive ? 60000 : 8000);
    while (!cancel_wait()) {
        const auto now = SDL_GetTicks();
        if (ui && !ui->tick(now < deadline ? unsigned(deadline - now) : 0)) return false;
        Windows_Message_Handler();
        if (cancel_wait()) break;
        if (!Ipx.Service()) return false;
        // Discovery has no ACK. Repeat the host announcement briefly so
        // a single lost packet cannot hide a duplicate host for a minute.
        if (now >= next && (!host || announcements)) {
            if (!Ipx.Send_Global_Message(&query, sizeof(query))) return false;
            if (host) --announcements;
            next = now + 350;
        }
        GlobalPacketType msg{};
        int size = 0;
        unsigned short product = 0;
        if (!Ipx.Get_Global_Message(&msg, &size, &peer, &product)) {
            SDL_Delay(4);
            continue;
        }
        if (size != sizeof(msg) || product != IPXGlobalConnClass::COMMAND_AND_CONQUER4 || peer.Is_Broadcast()) continue;
        if (msg.Command == NET_PUB_GAMEOPT) {
            if (host && bases) ra2::game::answer_lan_rules(msg, peer);
            continue;
        }
        if (ui && msg.Command == NET_QUERY_GAME && msg.PlayerInfo.BuildNumber == ra2::game::group_version) {
            ui->notice = LanNotice::players;
            GlobalPacketType reject{};
            reject.Command = NET_REJECT_JOIN;
            std::strcpy(reject.Name, "Group");
            reject.Reject.Why = int(ui->notice);
            ra2::net::send_closing_message(reject, peer);
            return false;
        }
        if (ui && msg.Command == NET_REJECT_JOIN && !std::strncmp(msg.Name, "Group", sizeof(msg.Name)) &&
            msg.Reject.Why == int(LanNotice::players)) {
            ui->notice = LanNotice::players;
            return false;
        }
        const bool same_role = ui && !std::strncmp(msg.Name, query.Name, sizeof(msg.Name));
        if (msg.Command == NET_QUERY_GAME && ((same_role && msg.PlayerInfo.BuildNumber == protocol) ||
                    (host && !std::strncmp(msg.Name, "Guest", sizeof(msg.Name))))) {
            if (!same_role && msg.PlayerInfo.BuildNumber == protocol &&
                msg.PlayerInfo.MinVersion == map && msg.PlayerInfo.MaxVersion == rules) {
                if (ui) ui->display_names[1] = ra2::game::read_lan_name(msg);
                // Late guests can miss all three host announcements. Use
                // the same acknowledged NET_ANSWER_GAME as Process_Global_Packet
                // with the display name attached only to this guest's reply.
                if (ui && !ui->display_names[0].empty()) {
                    GlobalPacketType reply{};
                    reply.Command = NET_ANSWER_GAME;
                    std::strcpy(reply.Name, Session.Handle);
                    reply.GameInfo.IsOpen = Session.NetOpen;
                    ra2::game::put_lan_name(reply, ui->display_names[0]);
                    return Ipx.Send_Global_Message(&reply, sizeof(reply), 1, &peer, 0, 0);
                }
                return Process_Global_Packet(&msg, &peer);
            }
            GlobalPacketType reject{};
            reject.Command = NET_REJECT_JOIN;
            std::strcpy(reject.Name, Session.Handle);
            if (ui) {
                ui->notice = same_role ? LanNotice::role : ui->mismatch(
                    msg.PlayerInfo.Flag, msg.PlayerInfo.Slot, msg.PlayerInfo.MinVersion != map);
                reject.Reject.Why = int(ui->notice);
            }
            ra2::net::send_closing_message(reject, peer);
        } else if (same_role && msg.Command == NET_REJECT_JOIN &&
                   msg.Reject.Why == int(LanNotice::role)) {
            ui->notice = LanNotice::role;
        } else if (!host && !std::strncmp(msg.Name, "Host", sizeof(msg.Name))) {
            if (msg.Command == NET_ANSWER_GAME && msg.GameInfo.IsOpen) {
                if (ui) ui->display_names[0] = ra2::game::read_lan_name(msg);
                return true;
            }
            if (msg.Command != NET_REJECT_JOIN) continue;
            if (ui) {
                const int why = msg.Reject.Why;
                const bool known = why == int(LanNotice::progress) || why == int(LanNotice::sentry) ||
                                   why == int(LanNotice::starting_units) || why == int(LanNotice::build_off_ally) ||
                                   why == int(LanNotice::tech_sites) ||
                                   (why >= int(LanNotice::mode) && why <= int(LanNotice::settings)) ||
                                   (why >= int(LanNotice::aircraft) && why <= int(LanNotice::crates) &&
                                    why != int(LanNotice::serial));
                ui->notice = known ? LanNotice(why) : LanNotice::settings;
            }
        } else continue;
        if (!ui) std::fprintf(stderr, "ra2: LAN mission or rules mismatch\n");
        return false;
    }
    if (status == Status::timeout) {
        if (ui) ui->notice = LanNotice::missing;
        else std::fprintf(stderr, "ra2: LAN lobby timed out\n");
    }
    return false;
}

bool click(const Coord &coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D pixel;
    if (!TacticalMap->Coord_To_Pixel(coord, pixel)) return false;
    return ra2::events::push_click(SDL_Point{pixel.X + TacticalRect.X, pixel.Y + TacticalRect.Y}, button);
}

void trace(int first)
{
    std::printf("frame %d crc %u flags %d %d", Frame, GameCRC, int(Scen->LocalFlags[10].Value), int(Scen->GlobalFlags[12].Value));
    for (int i = 0; i < Units.Count(); ++i) {
        const auto &u = *Units[i];
        auto p = u.PositionCoord;
        std::printf(" unit %d %d %d %d %d %d", u.House->HeapID, int(p.X), int(p.Y), int(p.Z), u.Strength, int(u.Get_Mission()));
    }
    if (Session.Type == GAME_SKIRMISH) {
        std::printf(" AI %d %d %d %d selected %d", int(Houses[1]->Enemy), int(Houses[1]->IsAllToHunt),
                    int(Session.Options.AIPlayers), int(Session.Options.ShortGame), CurrentObject.Count());
        if (Units.Count() == 2) std::printf(" targets %d %d", int(Units[0]->TarCom == Units[1]), int(Units[1]->TarCom == Units[0]));
    }
    // Local and remote commands can arrive in either order. Compare only
    // commands the engine actually executed, grouped by player as in Execute_DoList.
    for (int sender = 0; sender != 2; ++sender) {
        for (int i = first; i != DoList.Get_Tail(); i = (i + 1) & (MAX_EVENTS * 128 - 1)) {
            auto &event = DoList.Get_Array()[i];
            if (event.IsExecuted && event.Type == EventClass::MEGAMISSION && event.Frame == Frame - 1 && event.ID == sender) {
                auto &order = event.Data.MegaMission;
                std::printf(" order %d %d %d %d %d", int(event.ID), int(order.Mission), order.Whom.Encode(),
                            order.Target.Encode(), order.Destination.Encode());
            }
        }
    }
    auto random = Scen->RandomNumber;
    std::printf(" random %d\n", random());
    std::fflush(stdout);
}

int exercise(bool host)
{
    const int me = host ? 0 : 1;
    const char *mode = std::getenv("RA2_TEST_LAN_END");
    const bool leave = mode && !std::strcmp(mode, "leave");
    const bool timeout = mode && !std::strcmp(mode, "timeout");
    for (int tick = 0; tick < 600; ++tick) {
        if (Frame == 4) CHECK(click(Units[me]->PositionCoord));
        if (Frame == (host ? 8 : 24)) {
            CHECK(CurrentObject.Count() == 1 && CurrentObject[0] == Units[me]);
            CHECK(click((host ? Cell(16, 18) : Cell(25, 21)).As_Coord()));
        }
        if (Frame == 140) {
            CHECK(Units.Count() == 2);
            CHECK(click(Units[1 - me]->PositionCoord));
        }
        if (timeout && !host && Frame == 40) {
            std::puts("Guest disconnected");
            return 0;
        }
        const int first = DoList.Get_Head();
        const auto state = step_lan_mission(leave && !host && Frame == 40);
        if (state != Status::playing) {
            if (leave) {
                CHECK(state == (host ? Status::peer_left : Status::left));
                std::puts(host ? "Peer left" : "Local exit");
            } else if (timeout) {
                CHECK(host && state == Status::timeout);
                std::puts("Host timed out");
            } else {
                CHECK(state == Status::won || state == Status::lost);
                CHECK(Frame >= 300 && Units.Count() == 1 && Units[0]->Strength > 0);
                CHECK((state == Status::won) == (Units[0]->House == PlayerPtr));
                std::printf("Finished %d winner %d local %d %s\n", Frame, Units[0]->House->HeapID, me,
                            state == Status::won ? "won" : "lost");
            }
            return 0;
        }
        CHECK(Frame == tick + 1 && Session.NumPlayers == 2 && !Session.OutOfSync);
        trace(first);
    }
    return 1;
}
} // namespace

bool ra2::game::has_forces(int seat)
{
    if (seat < 0 || seat >= Houses.Count()) return false;
    auto *side = Houses[seat];
    if (!side || side->IsDefeated || side->Class->IsMultiplayPassive) return false;
    if (side->CurBuildings || side->AUQuantity.Total() || side->AIQuantity.Total() ||
        side->AAQuantity.Total()) return true;
    // The third refinery can count as a vehicle while deployed.
    return Rule->BuildRefinery.Count() > 2 && Rule->BuildRefinery[2] &&
           side->ABQuantity.Value(Rule->BuildRefinery[2]->HeapID) > 0;
}

LanMissionStatus lan_mission_outcome()
{
    if (!PlayerWins && !PlayerLoses) return Status::playing;
    // The two scouts can kill each other on the same tick. A lone infantry
    // unit or aircraft can still win a battle with ShortGame disabled.
    for (int seat = 0; seat < Houses.Count(); ++seat)
        if (ra2::game::has_forces(seat)) return PlayerWins ? Status::won : Status::lost;
    return Status::draw;
}

LanMissionStatus step_lan_mission(bool leave)
{
    if (status != Status::playing) return status;
    const bool serial = Session.Type == GAME_NULL_MODEM;
    const bool network = Session.Type == GAME_IPX || serial;
    ConnManClass& transport = serial ? static_cast<ConnManClass&>(NullModem) : static_cast<ConnManClass&>(Ipx);
    if (!network && (leave || !MainWindow)) return status = Status::left;
    const bool group = network && Session.MaxPlayers > 2;
    const auto humans = group && ra2::game::LanLobby::get() ? ra2::game::LanLobby::get()->seats.count : Session.MaxPlayers;
    const bool mixed = group && humans < Session.MaxPlayers;
    auto dropped = [&] {
        if (!group || Ipx.Num_Connections() == humans - 1) return false;
        // Only a synchronized EXIT sets IsGiverUpper. A sign-off or a
        // closed socket must not count as a victory for the other seats.
        for (int id = 0; id < humans; ++id)
            if (Houses[id] != PlayerPtr && Ipx.Connection_Index(id) < 0 && !Houses[id]->IsGiverUpper)
                return true;
        return false;
    };
    if (dropped()) return status = Status::timeout;
    if (network && !mixed && (Session.NumPlayers < 2 || !transport.Num_Connections()))
        return status = Status::peer_left;
    if (!MainWindow) {
        // A destroyed window can no longer run the queued EXIT command.
        if (serial) return status = Status::left;
        GlobalPacketType packet{};
        packet.Command = NET_SIGN_OFF;
        for (int i = 1; i < Session.Players.Count(); ++i)
            Ipx.Send_Global_Message(&packet, sizeof(packet), 0, &Session.Players[i]->Address);
        Ipx.Service();
        return status = Status::left;
    }
    // Use the original surrender + exit order from Surrender_Dialog.
    // Otherwise the departed player's base remains active for the rest.
    if (leave && group && !PlayerPtr->IsDefeated && !PlayerPtr->IsToDie &&
        !OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::DESTRUCT)))
        return status = Status::error;
    if (leave && !Queue_Exit()) return status = Status::error;
    do {
        deadline = SDL_GetTicks() + 5000;
        const bool stopped = Main_Loop();
        if (status != Status::playing) break;
        if (dropped()) return status = Status::timeout;
        status = lan_mission_outcome();
        if (status != Status::playing) break;
        if (PlayerAborts) status = Status::left;
        else if (network && !mixed && (Session.NumPlayers < 2 || !transport.Num_Connections()))
            status = !group ? Status::peer_left : PlayerPtr->IsDefeated ? Status::lost : Status::won;
        else if (stopped || Session.OutOfSync) status = Status::error;
    } while (leave && status == Status::playing);
    // The local EXIT can execute before the peer has acknowledged its copy.
    if (network && leave && status == Status::left && transport.Private_Num_Send()) {
        const auto until = SDL_GetTicks() + 1000;
        while (MainWindow && transport.Service() && transport.Private_Num_Send() && SDL_GetTicks() < until) {
            Windows_Message_Handler();
            SDL_Delay(4);
        }
    }
    return status;
}

namespace {
int start_match(bool host, unsigned port, bool interactive, bool bases = false, bool replay = false,
                int seed = 12345)
{
    const bool skirmish = Session.Type == GAME_SKIRMISH;
    Seed = seed;
    Scen->RandomNumber = Seed;
    NonCriticalRandomNumber = Seed;
    Options.GameSpeed = 0;

    const auto seats = !skirmish && bases && LanLobby::get() ? LanLobby::get()->seats : LanSeats{2, host ? 0 : 1};
    CHECK(seats.count >= 2 && seats.total() <= MAX_PLAYERS);
    const int me = seats.local;
    Session.MaxPlayers = seats.total();
    Session.NumPlayers = skirmish ? 1 : seats.count;
    const int side = skirmish ? preferred_skirmish_side() : me;
    Session.PrefColor = side;
    Init_Game_Modes();
    Session.MPGameMode = MultiplayerGameMode::Get(1);
    CHECK(Session.MPGameMode);
    Session.Options.MPModeIndex = 1;
    Session.Options.ScenarioIndex = -1;
    std::strcpy(Session.ScenarioFileName, "MISSION.MAP");
    Session.Options.Bases = true;
    Session.Options.UnitCount = 0;
    Session.Options.AIPlayers = skirmish ? 1 : 0;
    if (skirmish) {
        auto &ai = Session.Options.AISlots;
        ai.Countries[0] = ai.Colors[0] = 1 - side;
        ai.Starts[0] = 1;
        ai.Difficulties[0] = DIFF_NORMAL;
        ai.Allies[0] = -1;
    }
    Session.Options.AIDifficulty = DIFF_NORMAL;
    if (seats.computers) CHECK(ra2::game::configure_computers(seats.count, side));
    Session.Options.Credits = Rule->MPMoney;
    Session.Options.Goodies = false;
    Session.Options.FogOfWar = Rule->FogOfWar;
    if (bases) ra2::factory::battle_rules();
    else Session.Options.ShortGame = skirmish;
    CHECK(Rule->Do_HouseTypes(*RuleINI));
    for (int i = 0; i < HouseTypes.Count(); ++i) HouseTypes[i]->Read_INI(*RuleINI);
    CHECK(HouseTypes.Count() >= 4);
    for (int slot = 0; slot < Session.NumPlayers; ++slot) {
        const int i = seats.seat(slot);
        auto &node = *new NodeNameType{};
        CHECK(Session.Players.Add(&node));
        std::memcpy(node.Name, seats.wide(i), (wcslen(seats.wide(i)) + 1) * sizeof(wchar_t));
        node.Set_Country(skirmish ? side : seats.country(i));
        node.Set_Start(i);
        node.Set_Color(skirmish ? side : i);
        const int team = ra2::game::team_at(ra2::game::team_code(), i);
        node.Set_Team(team < 0 ? -2 : team);
        node.Player.SquadID = node.Player.ProcessTime = -1;
    }
    if (!skirmish && !replay) {
        std::memcpy(Session.MasterPlayerName, seats.wide(0), (wcslen(seats.wide(0)) + 1) * sizeof(wchar_t));
        CHECK(!PacketTransport);
        if (Session.Type == GAME_IPX) {
            CHECK(Ipx.Is_IPX());
            auto* ui = LanLobby::get();
            if (ui && ui->seats.total() > 2 && ui->test("group-loss")) PacketTransport = new GroupLossTest;
            else PacketTransport = new IPXInterfaceClass;
            Ipx.Set_Socket(htons(static_cast<unsigned short>(port)));
            if (!Init_Network()) {
                if (ui) ui->notice = LanNotice::unavailable;
                std::fprintf(stderr, "ra2: Init_Network failed on UDP port %u (Winsock error %d)\n", port, WSAGetLastError());
                return 1;
            }
        }
        if (!lobby(host, interactive, bases, port, Session.Players[1]->Address))
            return status == Status::left ? 0 : 2;
        // Call_Back receives NET_PROGRESS_REPORT only after the lobby has closed.
        Session.NetOpen = false;
        Cancel_Lan_Wait = cancel_wait;
        deadline = SDL_GetTicks() + 15000;
    }
    // Replays have local human houses but no remote loading progress.
    auto* lan = LanSave::current();
    const bool resume = lan && lan->restoring();
    Session.Play = replay;
    const bool loaded = resume ? lan->restore() : Read_Scenario(Session.ScenarioFileName);
    Session.Play = false;
    CHECK(loaded);
    CHECK(status == Status::playing && Houses.Count() == seats.total() + 2);
    CHECK(PlayerPtr == Houses[me]);
    if (!resume) {
        CHECK(Frame == 0);
        if (bases) CHECK(ra2::factory::starting_armies(seats.total()));
        else CHECK(Units.Count() == seats.total() && Units[me]->House == PlayerPtr);
    }
    CHECK(skirmish ? sync_skirmish_sides(false) : check_teams(resume));
    if (seats.computers) CHECK(check_computer_levels(seats.count, resume));
    for (int i = 0; i < seats.total(); ++i) {
        CHECK(Houses[i]->IsHuman == (skirmish ? i == 0 : i < seats.count) && Houses[i]->IsPlayerControl == (i == me));
        if (!resume && !bases) CHECK(Units[i]->House == Houses[i] && Units[i]->Strength == 120);
        // Assign_Houses fills these in for new games only. Index zero in
        // Session.Players is always the local player, even on a guest.
        if (resume && i < seats.count) Session.Players[seats.index(i)]->Player.ID = i;
        if (!skirmish) {
            const char* colour = i < 2 ? (i ? "Blue" : "Red") : seats.name(i);
            CHECK(Houses[i]->Scheme == Fetch_Scheme_Index_By_Name(colour, 53));
            CHECK(Houses[i]->StartingPoint == i);
            if (i < seats.count) CHECK(Session.Players[seats.index(i)]->Player.ID == i);
            else CHECK(Houses[i]->Difficulty == Session.Options.AISlots.Difficulties[i - seats.count]);
        }
    }
    if (replay) {
        CHECK(!PacketTransport && !Ipx.Num_Connections());
    } else if (Session.Type == GAME_NULL_MODEM) {
        CHECK(NullModem.Num_Connections() == 1 && Session.Am_I_Master() == host);
    } else if (!skirmish) {
        CHECK(Session.Create_Connections());
        CHECK(Session.Am_I_Master() == host);
        CHECK(Ipx.Num_Connections() == seats.count - 1);
        for (int i = 0; i < seats.count; ++i)
            if (i != me) CHECK(Ipx.Connection_Index(i) >= 0);
        Ipx.Set_Timing(MAX(TIMER_SECOND / 4, Ipx.Global_Response_Time() + 2), (unsigned)-1, 10 * TIMER_SECOND, true);
        Ipx.Set_External_Timing(MAX(TIMER_SECOND / 4, Ipx.Global_Response_Time() + 2), (unsigned)-1, 10 * TIMER_SECOND);
    }
    TacticalActive = ScenarioActive = true;
    Session.Resume();
    return 0;
}

constexpr char test_save[] = "skirmish.sav";

int exercise_skirmish(bool attack, bool save = false, int stop = -1)
{
    CHECK(!PacketTransport && Session.Players.Count() == 1 && Session.Options.AIPlayers == 1);
    CHECK(Houses[1]->Difficulty == DIFF_NORMAL && !Houses[1]->Is_Ally(PlayerPtr));
    CHECK(Houses[1]->StartingPoint == 1 && PlayerPtr->StartingPoint == 0);
    CHECK(Options.GameSpeed == 0 && Rule->PrismSupportModifier == 100);
    CHECK(PlayerPtr == Houses[0] && !Houses[1]->IsHuman && Units.Count() == 2);
    const int expected_orders = attack && Frame == 0 ? 1 : 0;
    if (attack) std::printf("Round %d\n", Frame);
    const auto start = Units[1]->PositionCoord;
    bool pursuing = false, targeting = false, damage = false;
    int player_orders = 0;
    for (int tick = Frame; tick < 600; ++tick) {
        // Only the human player receives input. The computer must choose and
        // approach the target itself, without any queued player commands.
        if (attack && Frame == 4) CHECK(click(Units[0]->PositionCoord));
        if (attack && Frame == 10) {
            CHECK(Units[0]->IsSelected);
            CHECK(click(Units[1]->PositionCoord));
        }
        const int first = DoList.Get_Tail();
        const auto state = step_lan_mission();
        CHECK(!PacketTransport && Session.Type == GAME_SKIRMISH);
        for (int i = first; i != DoList.Get_Tail(); i = (i + 1) & (MAX_EVENTS * 128 - 1)) {
            auto &event = DoList.Get_Array()[i];
            if (event.Type == EventClass::MEGAMISSION) {
                CHECK(event.ID == 0 && event.IsExecuted && event.Data.MegaMission.Mission == MISSION_ATTACK);
                ++player_orders;
            }
        }
        if (Units.Count() == 2) {
            const auto &p = Units[1]->PositionCoord;
            pursuing |= Houses[1]->IsAllToHunt && (p.X != start.X || p.Y != start.Y);
            targeting |= Houses[1]->Enemy == 0 && Units[1]->TarCom == Units[0];
            damage |= Units[0]->Strength < 120 && Units[1]->Strength < 120;
        }
        if (state != Status::playing) {
            CHECK(pursuing && targeting && damage && player_orders == expected_orders);
            CHECK(state == (attack ? Status::won : Status::lost));
            CHECK(Units.Count() == 1 && Units[0]->Strength > 0 && Units[0]->Strength < 120);
            CHECK(Units[0]->House == Houses[attack ? 0 : 1] && Houses[attack ? 1 : 0]->IsDefeated);
            CHECK(Scen->LocalFlags[10].Value && Scen->GlobalFlags[12].Value);
            std::printf("Skirmish %d frames, player orders %d, winner %d, %d HP\n",
                        Frame, player_orders, Units[0]->House->HeapID, Units[0]->Strength);
            return 0;
        }
        CHECK(Frame == tick + 1);
        if (save && Frame == 35) CHECK(Save_Game(test_save, L"Scout skirmish", false));
        if (attack) trace(first);
        if (Frame == stop) return 0;
    }
    return 1;
}
} // namespace

bool reset_skirmish_mission(const char *save)
{
    if (Session.Type != GAME_SKIRMISH || PacketTransport) return false;
    if (save && !Can_Load_Game(save, GAME_SKIRMISH)) return false;
    if (Session.Is_In_Game()) Session.Pause();
    TacticalActive = ScenarioActive = false;
    PlayerWins = PlayerLoses = PlayerRestarts = PlayerAborts = false;
    GameActive = true;
    SpecialDialog = SDLG_NONE;
    if (!save) {
        Scen->RandomNumber = Seed = 12345;
        NonCriticalRandomNumber = Seed;
    }
    if (!(save ? Load_Game(save) : Read_Scenario(Session.ScenarioFileName)) ||
        !sync_skirmish_sides(save != nullptr)) {
        status = Status::error;
        return false;
    }
    status = Status::playing;
    TacticalActive = ScenarioActive = true;
    Session.Resume();
    Options.GameSpeed = 0;
    return true;
}

int run_skirmish_mission(int (*play)())
{
    Mission mission(GAME_SKIRMISH);
    int result = start_match(true, 0, play != nullptr);
    if (result) return result;
    if (play) return play();
    const char *order = std::getenv("RA2_TEST_SKIRMISH_ORDER");
    if (order && !std::strcmp(order, "resume")) {
        CHECK(reset_skirmish_mission(test_save) && Frame == 35);
        return exercise_skirmish(true);
    }
    if (!order || std::strcmp(order, "attack")) return exercise_skirmish(false);
    CHECK(!exercise_skirmish(true, true));
    // Restart after victory, load while fighting, then restart after loading.
    CHECK(reset_skirmish_mission() && Frame == 0);
    CHECK(!exercise_skirmish(true, false, 95) && Frame == 95);
    CHECK(reset_skirmish_mission(test_save) && Frame == 35);
    CHECK(!exercise_skirmish(true));
    CHECK(reset_skirmish_mission() && Frame == 0);
    return exercise_skirmish(true);
}

int run_local_duel(bool host, int seed, const std::function<int()>& play)
{
    Mission mission(GAME_IPX);
    PlayerWins = PlayerLoses = PlayerRestarts = PlayerAborts = false;
    SpecialDialog = SDLG_NONE;
    Session.MultiplayerObserver = Session.SawGameCompletion = false;
    DoList.Init();
    OutList.Init();
    CHECK(!start_match(host, 0, false, true, true, seed));
    CHECK(!PacketTransport && !Ipx.Num_Connections() && Session.MaxPlayers == 2);
    CHECK(ra2::factory::Mission::network(true));
    // Both human houses are already initialized. Use the synchronous local
    // queue for the two batches of events instead of polling a network driver.
    Session.Type = GAME_SKIRMISH;
    const int result = play();
    Session.Type = GAME_IPX;
    ra2::factory::Mission::network(false);
    return result;
}

int run_lan_mission(bool host, unsigned port, int (*play)(bool), bool bases)
{
    const bool serial = ra2::game::serial_port(port);
    CHECK(serial ? play != nullptr : (port >= 1024 && port <= 65535));
    // The self-test never inherits LAN configuration from the user's shell.
    if (!play) {
        unsetenv("RA2_IPX_LOCAL");
        unsetenv("RA2_IPX_PEERS");
    }
    const char* mode = std::getenv("RA2_TRIAL_RECORD");
    const bool replay = play && mode && !std::strcmp(mode, "play");
    // Playback recreates all human seats from the file, without a lobby,
    // a packet driver, a modem or a connection to any other player.
    Mission mission(!replay && serial ? GAME_NULL_MODEM : GAME_IPX);
    LanSave save;
    if (play && !replay) {
        const auto seats = bases && LanLobby::get() ? LanLobby::get()->seats : LanSeats{2, host ? 0 : 1};
        const char* resume = std::getenv("RA2_TRIAL_RESUME");
        if (!save.setup(seats.count, seats.local, resume && !std::strcmp(resume, "1"))) {
            std::fputs("ra2: no compatible LAN save for this map, seat and settings\n", stderr);
            return int(LanNotice::save);
        }
    }
    int started = start_match(host, port, play != nullptr, bases, replay);
    if (started || status != Status::playing) {
        if (auto* ui = LanLobby::get(); ui && status == Status::timeout && ui->notice == LanNotice::none)
            return int(LanNotice::disconnected);
        return started;
    }
    if (bases) CHECK(play && ra2::factory::Mission::network(true));
    if (auto* ui = LanLobby::get()) ui->playing();
    if (const auto* ui = LanLobby::get(); ui && ui->self_test() && ui->seats.total() > 2)
        std::printf("seats %d local %d links %d\n", ui->seats.count, ui->seats.local, Ipx.Num_Connections());
    const int result = play ? play(host) : exercise(host);
    if (bases) ra2::factory::Mission::network(false);
    if (replay) CHECK(!PacketTransport && !Ipx.Num_Connections());
    else if (play && status == Status::playing) step_lan_mission(true);
    return result;
}
