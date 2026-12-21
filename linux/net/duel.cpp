// SPDX-License-Identifier: GPL-3.0-or-later
#include "duel.h"
#include "lan_text.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <unistd.h>
#include "always.h"
#include "geometry.h"
#include "rect.h"
#include "globals.h"
#include "ipxmgr.h"
#include "wspipx.h"
#include "session.h"
#include "closing_message.h"
#include "queue.h"
#include "_rules.h"
#include "rules.h"
#include "ground.hh"
#include "unittype.h"
#include "infatype.h"
#include "weapon.h"
#include "bullettype.h"

extern bool Init_Network();
extern void Shutdown_Network();
extern bool Process_Global_Packet(GlobalPacketType*, IPXAddressClass*);
extern int __fastcall Extract_Compressed_Events(void*, int);

namespace ra2::net {
namespace {
namespace sim = simulation::encounter;
using sim::State;
using sim::Side;
using sim::Outcome;
constexpr unsigned version = 0x44554c03; // Includes slope inference for maps without terrain art.
constexpr Uint64 retry_ms = 250;
constexpr Uint64 timeout_ms = 5000;
static_assert(sizeof(GlobalPacketType) <= WS_RECEIVE_BUFFER_LEN);
static_assert(max_room_length + 1 == std::min({sizeof(GlobalPacketType::Name),
    sizeof(Session.Handle), sizeof(Session.GameName) / sizeof(Session.GameName[0])}));

struct Command {
    MissionType mission = MISSION_NONE;
    int x = 0, y = 0;
};

struct Turn {
    Command order{};
    unsigned checksum = 0;
    bool ready = false;
};

// Compare the values that the running simulation actually loaded. Paths,
// installation names, handles and pointers are process-local and never sent.
std::uint64_t rules_id()
{
    std::uint64_t id = 14695981039346656037ULL;
    auto add = [&](unsigned value) { id = (id ^ value) * 1099511628211ULL; };
    add(Seed);
    add(Rule->ElevationIncrement);
    add(Rule->RadApplicationDelay);
    for (const auto& land : Ground) {
        for (const float cost : land.Cost) {
            unsigned bits;
            static_assert(sizeof(bits) == sizeof(cost));
            std::memcpy(&bits, &cost, sizeof(bits));
            add(bits);
        }
        add(land.Build);
    }
    auto unit = [&](const auto& type) {
        add(type.MaxStrength);
        add(type.Speed);
        add(type.MaxSpeed);
        add(type.ROT);
        const auto& weapon = *type.Weapons[0].Weapon;
        add(weapon.Attack);
        add(weapon.Range);
        add(weapon.ROF);
        add(weapon.MaxSpeed);
        add(weapon.OmniFire);
        add(weapon.Bullet->IsArcing);
    };
    unit(*UnitTypes[0]);
    unit(*InfantryTypes[0]);
    return id;
}

// Include both peers' game IDs so delayed frames from an earlier game cannot
// be applied to the next one. Hash the same integer positions on both sides.
unsigned checksum(const State& state, unsigned host, unsigned guest)
{
    unsigned sum = 2166136261U;
    auto add = [&](unsigned value) { sum = (sum ^ value) * 16777619U; };
    auto position = [&](const sim::Position& p) {
        add(int(p.x * 256));
        add(int(p.y * 256));
        add(int(p.altitude * 256));
    };
    auto unit = [&](const sim::Unit& u) {
        position(u.position);
        add(u.x);
        add(u.y);
        add(u.health);
        add(u.maximum);
        add(u.facing);
        add(u.moving);
        add(u.targeting);
        for (const char* p = u.mission; p && *p; ++p) add(*p);
    };
    add(host);
    add(guest);
    add(state.frame);
    add(unsigned(state.result));
    unit(state.vehicle);
    unit(state.infantry);
    add(state.shots.size());
    for (const auto& shot : state.shots) position(shot);
    return sum;
}

bool local_cell(const State& state, int x, int y)
{
    return std::any_of(state.cells.begin(), state.cells.end(), [&](const sim::Tile& cell) {
        return cell.local && cell.x == x && cell.y == y;
    });
}

// In this two-unit scenario, use fixed IDs on the wire. Local engine IDs can
// differ after loading a game in one of the processes before entering the LAN.
TargetClass actor(int player)
{
    TargetClass result;
    result.RTTI = RTTI_ABSTRACT;
    result.ID = player + 1;
    return result;
}

constexpr size_t header_size = offsetof(EventClass, Data) + sizeof(EventClass::EventData::FrameInfo);
constexpr size_t order_size = 2 + sizeof(EventClass::EventData::MegaMission);
static_assert(header_size == 14 && order_size == 25);

bool send_turn(int sender, int frame, const Turn& turn)
{
    // Same compressed layout as Build_Send_Packet. A MEGAMISSION here always
    // carries one explicit unit, never a reference to a saved unit selection.
    unsigned char packet[header_size + order_size]{};
    EventClass header(sender, EventClass::FRAMEINFO);
    header.IsExecuted = false;
    header.Frame = frame;
    header.Data.FrameInfo.CRC = turn.checksum;
    header.Data.FrameInfo.CommandCount = turn.order.mission != MISSION_NONE;
    header.Data.FrameInfo.Delay = 1;
    std::memcpy(packet, &header, header_size);
    packet[1] = 0; // Padding bits of IsExecuted.
    int size = header_size;
    if (header.Data.FrameInfo.CommandCount) {
        const auto& cmd = turn.order;
        TargetClass none(static_cast<AbstractClass const*>(nullptr));
        TargetClass target = cmd.mission == MISSION_ATTACK ? actor(1-sender) : none;
        TargetClass destination = cmd.mission == MISSION_MOVE ? TargetClass(Cell(cmd.x, cmd.y)) : none;
        EventClass event(sender, actor(sender), cmd.mission, target, destination, none);
        event.Data.MegaMission.Slot = 0;
        packet[size++] = event.Type;
        packet[size++] = 1;
        std::memcpy(packet + size, &event.Data.MegaMission, sizeof(event.Data.MegaMission));
        size += sizeof(event.Data.MegaMission);
    }
    return Ipx.Send_Private_Message(packet, size, 1, 1-sender);
}

bool receive_turn(unsigned char* packet, int size, int sender, const State& state, Turn& turn)
{
    // Check the exact form before the engine looks up variable event lengths
    // or accesses its saved selection slots. Never execute network IDs.
    const bool order = size == header_size + order_size;
    if ((!order && size != header_size) || packet[0] != EventClass::FRAMEINFO ||
        (order && (packet[header_size] != EventClass::MEGAMISSION || packet[header_size+1] != 1)) ||
        DoList.Count) return false;
    struct ResetQueue { ~ResetQueue() { DoList.Init(); } } reset;
    if (Extract_Compressed_Events(packet, size) != 1 + int(order)) return false;
    const auto& header = DoList[0];
    if (header.ID != sender || header.Frame != state.frame + 1 ||
        header.Data.FrameInfo.CommandCount != int(order) || header.Data.FrameInfo.Delay != 1) return false;
    turn = {};
    turn.checksum = header.Data.FrameInfo.CRC;
    if (order) {
        const auto& m = DoList[1].Data.MegaMission;
        if (m.Whom.RTTI != RTTI_ABSTRACT || m.Whom.ID != sender+1 ||
            m.IsPlanningEvent || m.Slot || m.Follow.Is_Valid()) return false;
        if (m.Mission == MISSION_MOVE) {
            if (m.Destination.RTTI != RTTI_CELL || m.Target.Is_Valid()) return false;
            const int x = m.Destination.ID % 1000, y = m.Destination.ID / 1000;
            if (!local_cell(state, x, y)) return false;
            turn.order = {MISSION_MOVE, x, y};
        } else if (m.Mission == MISSION_ATTACK) {
            if (m.Target.RTTI != RTTI_ABSTRACT || m.Target.ID != 2-sender || m.Destination.Is_Valid())
                return false;
            turn.order.mission = MISSION_ATTACK;
        } else if (m.Mission == MISSION_STOP) {
            if (m.Target.Is_Valid() || m.Destination.Is_Valid()) return false;
            turn.order.mission = MISSION_STOP;
        } else return false;
    }
    turn.ready = true;
    return true;
}

void execute(State& state, Side side, const Command& order)
{
    // A previously legal order may have become impossible while in flight
    // (e.g. the other unit moved onto that tile). Both peers ignore it.
    switch (order.mission) {
    case MISSION_MOVE: sim::move(state, side, order.x, order.y); break;
    case MISSION_ATTACK: sim::attack(state, side); break;
    case MISSION_STOP: sim::stop(state, side); break;
    default: break;
    }
}

} // namespace

bool valid_room(std::string_view room)
{
    return !room.empty() && room.size() <= max_room_length && visible_lan_text(room);
}

struct Duel::Match {
    State& state;
    const int player;
    const int other;
    Phase phase = Phase::idle;
    bool world = false, network = false, connected = false, signed_off = false;
    IPXAddressClass peer;
    char room[MPLAYER_NAME_MAX]{};
    char handle[MPLAYER_NAME_MAX]{};
    wchar_t name[MPLAYER_NAME_MAX]{};
    const bool old_open = Session.NetOpen;
    const bool old_stealth = Session.NetStealth;
    Uint64 last_packet = 0, next_retry = 0;
    unsigned host = 0, guest = 0;
    std::uint64_t map = 0, rules = 0;
    Turn turns[2]{};
    std::deque<Command> commands;

    Match(State& state, Role role) : state(state), player(role == Role::guest), other(1-player) {}
    ~Match() { shutdown(); }

    bool start(unsigned port, const char* requested, const sim::Battlefield* field)
    {
        if (port < 1024 || port > 65535 || !requested || !valid_room(requested) ||
            !MainWindow || PacketTransport || DoList.Count || Ipx.Num_Connections() || !Ipx.Is_IPX())
            return false;
        wchar_t game_name[MPLAYER_NAME_MAX]{};
        if (!MultiByteToWideChar(CP_UTF8, 0, requested, -1, game_name, MPLAYER_NAME_MAX)) return false;
        std::strcpy(room, requested);
        if (!sim::open_duel(state, field)) return false;
        world = true;
        map = field ? sim::terrain_id(*field) : 0;
        rules = rules_id();
        std::memcpy(handle, Session.Handle, sizeof(handle));
        std::memcpy(name, Session.GameName, sizeof(name));
        std::strcpy(Session.Handle, room);
        std::memcpy(Session.GameName, game_name, sizeof(game_name));
        Session.NetOpen = !player;
        Session.NetStealth = false;
        PacketTransport = new IPXInterfaceClass;
        network = true;
        Ipx.Set_Socket(htons(static_cast<unsigned short>(port)));
        // Keep the small scenario in its normal simulation mode. The native
        // LAN transport only needs GAME_IPX while initializing the socket.
        const auto type = Session.Type;
        Session.Type = GAME_IPX;
        bool ok = Init_Network();
        Session.Type = type;
        if (!ok) return false;
        const unsigned id = unsigned(SDL_GetTicksNS()) ^ unsigned(getpid());
        (player ? guest : host) = id ? id : 1;
        phase = player ? Phase::searching : Phase::hosting;
        return true;
    }

    void sign_off()
    {
        if (!connected || signed_off || phase == Phase::timeout) return;
        signed_off = true;
        send(NET_SIGN_OFF);
    }

    void shutdown()
    {
        if (network) {
            sign_off();
            if (connected) Ipx.Delete_Connection(other);
            Shutdown_Network();
            std::memcpy(Session.Handle, handle, sizeof(handle));
            std::memcpy(Session.GameName, name, sizeof(name));
            Session.NetOpen = old_open;
            Session.NetStealth = old_stealth;
            connected = network = false;
        }
        if (world) {
            sim::close();
            world = false;
        }
    }

    bool enqueue(Command order)
    {
        if (phase != Phase::playing || state.result != Outcome::running ||
            !state.vehicle.health || !state.infantry.health || commands.size() >= 8) return false;
        if (order.mission == MISSION_MOVE) {
            const auto& enemy = player ? state.vehicle : state.infantry;
            if (!local_cell(state, order.x, order.y) || (order.x == enemy.x && order.y == enemy.y)) return false;
        }
        commands.push_back(order);
        return true;
    }

    // Discovery is broadcast. All subsequent messages are unicast and scoped
    // to this room and pair of game IDs. Retry the current join stage only.
    void send(NetCommandType command)
    {
        GlobalPacketType packet{};
        packet.Command = command;
        std::strcpy(packet.Name, room);
        packet.PlayerInfo.BuildNumber = version;
        packet.PlayerInfo.NameCRC = host;
        packet.PlayerInfo.Flag = guest;
        // The Linux protocol reserves these four 32-bit fields in PlayerInfo.
        packet.PlayerInfo.MinVersion = unsigned(map);
        packet.PlayerInfo.MaxVersion = unsigned(map >> 32);
        packet.PlayerInfo.CheatCheck = int(rules);
        packet.PlayerInfo.AICheatCheck = int(rules >> 32);
        if (command == NET_REJECT_JOIN || command == NET_SIGN_OFF) send_closing_message(packet, peer);
        else Ipx.Send_Global_Message(&packet, sizeof(packet), 0, command == NET_QUERY_GAME ? nullptr : &peer);
    }

    bool compatible(const GlobalPacketType& packet)
    {
        const auto& info = packet.PlayerInfo;
        if (info.MinVersion != unsigned(map) || info.MaxVersion != unsigned(map >> 32))
            phase = Phase::map_mismatch;
        else if (unsigned(info.CheatCheck) != unsigned(rules) ||
                 unsigned(info.AICheatCheck) != unsigned(rules >> 32))
            phase = Phase::rules_mismatch;
        else
            return true;
        return false;
    }

    bool connect(IPXAddressClass& address)
    {
        peer = address;
        wchar_t vehicle[] = L"Vehicle", infantry[] = L"Infantry";
        connected = Ipx.Create_Connection(other, player ? vehicle : infantry, &peer);
        if (!connected) phase = Phase::failed;
        return connected;
    }

    void lobby(GlobalPacketType& packet, IPXAddressClass& address, Uint64 now)
    {
        if (address.Is_Broadcast() || std::strncmp(packet.Name, room, sizeof(room))) return;
        if (packet.Command == NET_ANSWER_GAME) {
            if (phase != Phase::searching || !packet.GameInfo.IsOpen) return;
            peer = address;
            phase = Phase::joining;
            last_packet = now;
            next_retry = 0;
            return;
        }
        if (packet.PlayerInfo.BuildNumber != version) return;
        if (phase == Phase::hosting && packet.Command == NET_QUERY_GAME) {
            Process_Global_Packet(&packet, &address);
            return;
        }
        if (phase == Phase::hosting && packet.Command == NET_QUERY_JOIN && packet.PlayerInfo.Flag) {
            guest = packet.PlayerInfo.Flag;
            Session.NetOpen = false;
            if (!compatible(packet)) {
                peer = address;
                send(NET_REJECT_JOIN);
                return;
            }
            if (!connect(address)) return;
            phase = Phase::joining;
            last_packet = now;
            next_retry = 0;
            return;
        }
        if (address != peer || packet.PlayerInfo.Flag != guest || !guest) return;
        if (player && phase == Phase::joining && !connected && packet.PlayerInfo.NameCRC &&
            (packet.Command == NET_CONFIRM_JOIN || packet.Command == NET_REJECT_JOIN)) {
            if (!compatible(packet)) return;
            if (packet.Command == NET_REJECT_JOIN) {
                phase = Phase::failed;
                return;
            }
            if (!connect(address)) return;
            host = packet.PlayerInfo.NameCRC;
            last_packet = now;
            next_retry = 0;
            return;
        }
        if (!connected || packet.PlayerInfo.NameCRC != host) return;
        if (packet.Command == NET_SIGN_OFF) {
            signed_off = true;
            // The peer may close immediately after its final acknowledgement.
            // At this point both final states may already have been compared.
            phase = state.result != Outcome::running && turns[0].ready && turns[1].ready &&
                    turns[0].checksum == turns[1].checksum ? Phase::finished : Phase::peer_left;
            return;
        }
        if (!player && packet.Command == NET_READY_TO_GO) {
            send(NET_GO);
        } else if (!player || packet.Command != NET_GO) return;
        if (phase == Phase::joining) {
            phase = Phase::playing;
            last_packet = now;
        }
    }

    void service_lobby(Uint64 now)
    {
        unsigned char buffer[WS_RECEIVE_BUFFER_LEN]{};
        IPXAddressClass address;
        int size;
        unsigned short product;
        while (Ipx.Get_Global_Message(buffer, &size, &address, &product)) {
            if (size != sizeof(GlobalPacketType) || product != IPXGlobalConnClass::COMMAND_AND_CONQUER4) continue;
            GlobalPacketType packet;
            std::memcpy(&packet, buffer, sizeof(packet));
            lobby(packet, address, now);
        }
        if (now < next_retry) return;
        next_retry = now + retry_ms;
        if (phase == Phase::searching) send(NET_QUERY_GAME);
        if (phase == Phase::joining)
            send(!player ? NET_CONFIRM_JOIN : connected ? NET_READY_TO_GO : NET_QUERY_JOIN);
    }

    void tick(Uint64 now, bool advance)
    {
        auto& remote = turns[other];
        auto& local = turns[player];
        if (!remote.ready) {
            unsigned char packet[WS_RECEIVE_BUFFER_LEN]{};
            int size, sender;
            if (Ipx.Get_Private_Message(packet, &size, &sender)) {
                if (sender != other || !receive_turn(packet, size, sender, state, remote)) {
                    phase = Phase::mismatch;
                    return;
                }
                last_packet = now;
            }
        }
        const bool final = state.result != Outcome::running;
        if (!local.ready && (advance || final)) {
            local.checksum = checksum(state, host, guest);
            if (!final && !commands.empty()) local.order = commands.front();
            if (!send_turn(player, state.frame + 1, local)) {
                phase = Phase::failed;
                return;
            }
            if (!commands.empty()) commands.pop_front();
            local.ready = true;
        }
        if (!remote.ready || !local.ready) return;
        if (remote.checksum != local.checksum) {
            phase = Phase::mismatch;
            return;
        }
        if (final) {
            // Keep servicing the reliable IPX queue until the peer has also
            // received our final state. The UI can close as soon as we finish.
            if (!Ipx.Private_Num_Send(other)) phase = Phase::finished;
            return;
        }
        // Both peers use the identical order, including simultaneous inputs.
        execute(state, Side::vehicle, turns[0].order);
        execute(state, Side::infantry, turns[1].order);
        if (!sim::step(state)) phase = Phase::failed;
        turns[0] = turns[1] = {};
    }

    bool poll(bool advance)
    {
        if (phase != Phase::hosting && phase != Phase::searching &&
            phase != Phase::joining && phase != Phase::playing) return false;
        const auto previous = phase;
        const int frame = state.frame;
        const auto now = SDL_GetTicks();
        Ipx.Service();
        if (phase == Phase::playing) tick(now, advance);
        if (phase != Phase::failed && phase != Phase::mismatch) service_lobby(now);
        Ipx.Service();
        // A player can leave the result screen open. Confirm the final
        // turn now, while both players are still servicing their queues.
        if (phase == Phase::finished) sign_off();
        if ((phase == Phase::playing || phase == Phase::joining) && now - last_packet >= timeout_ms)
            phase = Phase::timeout;
        return previous != phase || frame != state.frame;
    }
};

Duel::Duel() = default;
Duel::~Duel() = default;

bool Duel::start(State& state, Role role, unsigned port, const char* room, const sim::Battlefield* field)
{
    if (match) return false;
    match = std::make_unique<Match>(state, role);
    if (match->start(port, room, field)) return true;
    match->shutdown();
    match->phase = Phase::failed;
    return false;
}

void Duel::close() { match.reset(); }
bool Duel::poll(bool advance) { return match && match->poll(advance); }
bool Duel::move(int x, int y) { return match && match->enqueue({MISSION_MOVE, x, y}); }
bool Duel::attack() { return match && match->enqueue({MISSION_ATTACK}); }
bool Duel::stop() { return match && match->enqueue({MISSION_STOP}); }
Phase Duel::phase() const { return match ? match->phase : Phase::idle; }

const char* Duel::status() const
{
    switch (phase()) {
    case Phase::idle: return "IDLE";
    case Phase::hosting: return "WAITING";
    case Phase::searching: return "SEARCHING";
    case Phase::joining: return "JOINING";
    case Phase::playing: return "LIVE";
    case Phase::finished: return "FINISHED";
    case Phase::peer_left: return "PEER LEFT";
    case Phase::timeout: return "TIMEOUT";
    case Phase::map_mismatch: return "MAP MISMATCH";
    case Phase::rules_mismatch: return "RULES MISMATCH";
    case Phase::mismatch: return "OUT OF SYNC";
    default: return "LAN ERROR";
    }
}
} // namespace ra2::net
