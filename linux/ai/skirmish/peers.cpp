// SPDX-License-Identifier: GPL-3.0-or-later
// Frame and order handling for local skirmishes. Two-player battles run
// in lockstep without sending native events through the Python interface.
#include "peers.h"
#include <SDL3/SDL_stdinc.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "event.h"
#include "factory.h"
#include "foot.h"
#include "house.h"
#include "houstype.h"
#include "airctype.h"
#include "builtype.h"
#include "infatype.h"
#include "unittype.h"
#include "mainloop.h"
#include "queue.h"
#include "scenario.h"

extern bool (*TrialLocalOrders)();

namespace ra2::bot {
namespace {
using Clock = std::chrono::steady_clock;
int link_fd = -1, seat = -1, ticks;
bool synchronized;

bool unnamed(int fd, bool peer)
{
    sockaddr_un address{};
    auto* addr = reinterpret_cast<sockaddr*>(&address);
    socklen_t n = sizeof(address);
    if ((peer ? getpeername(fd, addr, &n) : getsockname(fd, addr, &n)) != 0 ||
        address.sun_family != AF_UNIX) return false;
    constexpr auto prefix = offsetof(sockaddr_un, sun_path);
#ifdef __APPLE__
    // Darwin can pad an unnamed socket address. There is no abstract namespace.
    return n >= prefix && n <= sizeof(address) && !address.sun_path[0];
#else
    return n == prefix; // Also excludes abstract Unix sockets.
#endif
}

bool transfer(bool writing, void* data, size_t size, Clock::time_point deadline)
{
    auto* bytes = static_cast<char*>(data);
    while (size) {
        if (Clock::now() >= deadline) return false;
        int flags = MSG_DONTWAIT;
#ifdef MSG_NOSIGNAL
        if (writing) flags |= MSG_NOSIGNAL;
#endif
        const auto n = writing ? send(link_fd, bytes, size, flags) : recv(link_fd, bytes, size, flags);
        if (n > 0) {
            bytes += n;
            size -= n;
            continue;
        }
        if (!n) return false;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return false;
        pollfd pending{link_fd, short(writing ? POLLOUT : POLLIN), 0};
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
        if (ms.count() <= 0) return false;
        const auto ready = poll(&pending, 1, int(ms.count()));
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0 || !(pending.revents & pending.events)) return false;
    }
    return true;
}

enum Phase { orders = 1, position, reset };
struct Header {
    uint32_t magic = 0x52413201;
    int32_t phase, side, frame, argument, count;
    uint32_t houses, objects, production, terrain, random;
};

bool exchange(Header& mine, Header& other, Clock::time_point deadline)
{
    // Latch the player at frame 0. The losing player's camera can change to
    // observer mode while the engine is settling a simultaneous elimination.
    if (seat < 0) {
        if (!PlayerPtr || Houses.Count() < 2) return false;
        seat = PlayerPtr == Houses[0] ? 0 : PlayerPtr == Houses[1] ? 1 : -1;
        if (seat < 0) return false;
    }
    mine.frame = Frame;
    mine.side = seat;
    return transfer(true, &mine, sizeof(mine), deadline) &&
           transfer(false, &other, sizeof(other), deadline) &&
           other.magic == mine.magic && other.side == 1 - seat && other.frame == Frame &&
           other.phase == mine.phase && other.argument == mine.argument &&
           other.count >= 0 && other.count <= (mine.phase == orders ? MAX_EVENTS : 0);
}

bool valid_cell(int x, int y)
{
    return x >= 0 && y >= 0 && x < MAP_CELL_W && y < MAP_CELL_H &&
           Map.In_Radar(Cell(x, y)) && Map.Is_Valid(Cell(x, y));
}

bool cell(const xTargetClass& t)
{
    return t.RTTI == RTTI_CELL && t.ID >= 0 && valid_cell(t.ID % 1000, t.ID / 1000);
}

bool object(const xTargetClass& t, int owner = -1)
{
    if (t.RTTI != RTTI_ABSTRACT || t.ID < 0 || t.ID > Scen->UniqueID) return false;
    const auto* unit = t.As_Techno();
    return unit && (owner < 0 || unit->House == Houses[owner]);
}

// Queue_AI runs after the logic tick. If an actor was killed or taken over
// after the click, discard its local order instead of addressing the new
// owner. A received order must still resolve on the other copy of the map.
bool obsolete(const EventClass& e)
{
    const int owner = e.ID;
    auto lost = [](const xTargetClass& ref, int owner = -1) {
        return ref.RTTI == RTTI_ABSTRACT && !object(ref, owner);
    };
    switch (e.Type) {
    case EventClass::IDLE: case EventClass::DEPLOY:
        return lost(e.Data.Target.Whom, owner);
    case EventClass::ARCHIVE:
        return lost(e.Data.NavCom.Whom, owner) || lost(e.Data.NavCom.Where);
    case EventClass::MEGAMISSION: {
        const auto& m = e.Data.MegaMission;
        return lost(m.Whom, owner) || lost(m.Target) ||
               lost(m.Destination, m.Mission == MISSION_ENTER ? owner : -1);
    }
    default:
        return false;
    }
}

bool discard_obsolete_orders()
{
    // In a solo battle house 0 is the bot. The AI can enqueue its own
    // factory orders too. Keep those and preserve the queue's timestamps.
    // Compact towards the tail so Next() can drop the unused head slots.
    int dropped = 0;
    for (int i = OutList.Count - 1; i >= 0; --i) {
        const auto& order = OutList[i];
        if (order.ID == 0 && obsolete(order)) {
            ++dropped;
        } else if (dropped) {
            OutList[i + dropped] = order;
            OutList.Timing(i + dropped) = OutList.Timing(i);
        }
    }
    while (dropped-- > 0) OutList.Next();
    return true;
}

const TechnoTypeClass* product(int type, int id)
{
    if (id < 0) return nullptr;
    switch (type) {
    case RTTI_BUILDINGTYPE: return id < BuildingTypes.Count() ? BuildingTypes[id] : nullptr;
    case RTTI_UNITTYPE: return id < UnitTypes.Count() ? UnitTypes[id] : nullptr;
    case RTTI_INFANTRYTYPE: return id < InfantryTypes.Count() ? InfantryTypes[id] : nullptr;
    case RTTI_AIRCRAFTTYPE: return id < AircraftTypes.Count() ? AircraftTypes[id] : nullptr;
    default: return nullptr;
    }
}

bool allowed(const EventClass& e, int owner)
{
    if (e.ID != owner || e.Frame < 0 || e.Frame < Frame - 1 || e.Frame > Frame) return false;
    switch (e.Type) {
    case EventClass::PRODUCE: case EventClass::SUSPEND:
    case EventClass::ABANDON: case EventClass::ABANDON_ALL: {
        const auto& order = e.Data.Specific;
        const auto* type = product(order.Type, order.ID);
        return type && order.IsNaval == int(type->Naval);
    }
    case EventClass::PLACE: {
        const auto& p = e.Data.Place;
        if (p.Type == RTTI_BUILDING) {
            const auto* type = product(RTTI_BUILDINGTYPE, p.ID);
            return type && p.IsNaval == int(type->Naval) && valid_cell(p.Where.X, p.Where.Y);
        }
        // Sidebar completion places the next item directly at its factory.
        return (p.Type == RTTI_UNIT || p.Type == RTTI_INFANTRY || p.Type == RTTI_AIRCRAFT) &&
               (p.IsNaval == 0 || (p.Type == RTTI_UNIT && p.IsNaval == 1)) && p.ID == -1 &&
               p.Where.X == CELL_NONE.X && p.Where.Y == CELL_NONE.Y;
    }
    case EventClass::IDLE: case EventClass::DEPLOY:
        return object(e.Data.Target.Whom, owner);
    case EventClass::ARCHIVE:
        return object(e.Data.NavCom.Whom, owner) &&
               (cell(e.Data.NavCom.Where) || object(e.Data.NavCom.Where));
    case EventClass::MEGAMISSION: {
        const auto& m = e.Data.MegaMission;
        if (!object(m.Whom, owner) || m.Follow.Is_Valid() || m.IsPlanningEvent) return false;
        switch (m.Mission) {
        case MISSION_MOVE: case MISSION_ATTACK_MOVE:
            return !m.Target.Is_Valid() && cell(m.Destination);
        case MISSION_HARVEST:
            return !m.Target.Is_Valid() && (!m.Destination.Is_Valid() || cell(m.Destination));
        case MISSION_ATTACK:
            return object(m.Target) && !m.Destination.Is_Valid();
        case MISSION_SABOTAGE: case MISSION_CAPTURE:
            return !m.Target.Is_Valid() && object(m.Destination);
        case MISSION_ENTER:
            return !m.Target.Is_Valid() && object(m.Destination, owner);
        case MISSION_GUARD_AREA:
            return cell(m.Target) && !m.Destination.Is_Valid();
        default:
            return false;
        }
    }
    default:
        return false;
    }
}

// Send only the fixed data fields of permitted commands. In particular,
// EventClass also contains unused tail bytes and a pointer-bearing union.
struct Order {
    int32_t type, frame;
    unsigned char data[24];
};
static_assert(sizeof(Order) == 32 && sizeof(EventClass::EventData::MegaMissionData) == 23);

bool encode(const EventClass& e, Order& order)
{
    if (!allowed(e, seat) || EventClass::EventLength[e.Type] > sizeof(order.data)) return false;
    order = {};
    order.type = e.Type;
    order.frame = e.Frame;
    if (e.Type == EventClass::MEGAMISSION) {
        EventClass::EventData::MegaMissionData m;
        std::memcpy(&m, &e.Data.MegaMission, sizeof(m));
        m.Slot = 0; // This IPX packing field and absent IDs are uninitialized.
        for (auto* t : {&m.Target, &m.Destination, &m.Follow})
            if (!t->Is_Valid()) t->ID = 0;
        std::memcpy(order.data, &m, sizeof(m));
    } else {
        std::memcpy(order.data, &e.Data, EventClass::EventLength[e.Type]);
    }
    return true;
}

bool decode(const Order& order, int owner, EventClass& e)
{
    if (order.type < 0 || order.type >= EventClass::LAST_EVENT ||
        EventClass::EventLength[order.type] > sizeof(order.data)) return false;
    if (order.type == EventClass::PLACE || order.type == EventClass::PRODUCE ||
        order.type == EventClass::ABANDON || order.type == EventClass::ABANDON_ALL ||
        order.type == EventClass::SUSPEND) {
        // Check the raw integer before interpreting it as an RTTIType.
        int type;
        static_assert(sizeof(type) == sizeof(RTTIType));
        std::memcpy(&type, order.data, sizeof(type));
        if (type < 0 || type >= RTTI_COUNT) return false;
    }
    std::memset(&e, 0, sizeof e);
    e.Frame = order.frame;
    e.ID = owner;
    e.Type = order.type;
    std::memcpy(&e.Data, order.data, EventClass::EventLength[e.Type]);
    return allowed(e, owner);
}

bool exchange_orders()
{
    Header mine{}, other{};
    mine.phase = orders;
    mine.argument = ticks;
    Order batch[2][MAX_EVENTS];
    for (int i = 0; i < OutList.Count; ++i) {
        const auto& e = OutList[i];
        if (e.ID != seat || obsolete(e)) continue;
        if (mine.count == MAX_EVENTS || !encode(e, batch[seat][mine.count++])) {
            std::fprintf(stderr, "ra2: unexpected skirmish order %d at frame %d\n", int(e.Type), int(Frame));
            return false;
        }
    }
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    if (!exchange(mine, other, deadline) ||
        DoList.Count + mine.count + other.count > MAX_EVENTS * 128) return false;
    // Both sides first transfer seat 0, then seat 1. This also works with
    // smaller socket buffers than a full batch, and fixes the execution order.
    for (int side = 0; side < 2; ++side) {
        auto count = side == seat ? mine.count : other.count;
        if (!transfer(side == seat, batch[side], count * sizeof(Order), deadline)) return false;
        for (int i = 0; i < count; ++i) {
            EventClass e;
            if (!decode(batch[side][i], side, e) || !DoList.Add(e)) return false;
        }
    }
    OutList.Init();
    return true;
}

// The built-in multiplayer CRC consumes an RNG value. Compare selected global
// state ourselves, without reading a player's selection, radar, or local fog.
void snapshot(Header& out)
{
    static std::vector<int> values;
    auto finish = [&] {
        auto hash = SDL_crc32(0, values.data(), values.size() * sizeof(int));
        values.clear();
        return hash;
    };
    values.push_back(Scen->Special.IsFogOfWar);
    for (int i = 0; i < 2; ++i) {
        auto* h = Houses[i];
        values.insert(values.end(), {h->Class->House, h->IsHuman, h->IsDefeated, h->Power,
            h->Drain, int(h->Available_Money()), int(h->CreditsSpent), h->UnitsLost, h->BuildingsLost});
    }
    out.houses = finish();
    values.push_back(Technos.Count());
    for (int i = 0; i < Technos.Count(); ++i) {
        const auto* t = Technos[i];
        const auto* type = t->Techno_Type_Class();
        values.insert(values.end(), {t->Fetch_ID(), t->Fetch_RTTI(), type ? type->Fetch_Heap_ID() : -1,
            t->House ? int(t->House->HeapID) : -1, t->IsInLimbo, t->Strength});
        if (t->IsInLimbo || !t->IsActive || t->Strength <= 0) continue;
        const auto p = t->PositionCoord;
        values.insert(values.end(), {p.X, p.Y, p.Z, int(t->PrimaryFacing.Current().As_Dir256()),
            t->Ammo, t->Cloak, t->CurrentMission, t->MissionQueue, t->Status, TargetClass(t->TarCom).Encode()});
        if (t->Is_Foot()) values.push_back(TargetClass(static_cast<const FootClass*>(t)->NavCom).Encode());
    }
    out.objects = finish();
    values.push_back(Factories.Count());
    for (int i = 0; i < Factories.Count(); ++i) {
        auto* f = Factories[i];
        auto* pending = f->Get_Object();
        values.insert(values.end(), {f->Get_House() ? int(f->Get_House()->HeapID) : -1,
            pending ? pending->Fetch_ID() : -1, f->Completion(), f->Is_Suspended(), f->Is_On_Hold()});
        auto queue = [&](const auto& types) {
            for (int n = 0; n < types.Count(); ++n) values.push_back(f->Total(types[n]));
        };
        queue(UnitTypes);
        queue(InfantryTypes);
        queue(AircraftTypes);
        queue(BuildingTypes);
    }
    out.production = finish();

    // Keep only indices across ticks. A fresh scenario replaces Map.Array.
    static std::vector<int> cells;
    if (Frame == 0 || cells.empty()) {
        cells.clear();
        for (int y = 1; y <= 2 * Map.PlayRect.Height; ++y) {
            for (int x = 0; x < Map.PlayRect.Width; ++x) {
                const auto p = Map.PlayRect_To_Cell(Cell(x, y));
                if (valid_cell(p.X, p.Y)) cells.push_back(p.X + p.Y * MAP_CELL_W);
            }
        }
    }
    values.push_back(Map.PlayRect.Width);
    values.push_back(Map.PlayRect.Height);
    for (int index : cells) {
        const auto* tile = Map.Array[index];
        if (!tile) {
            values.push_back(-1);
            continue;
        }
        if (Frame == 0) values.insert(values.end(), {index, tile->ITType, tile->SubTile, tile->Height});
        values.push_back(int((uint32_t(tile->Overlay) << 16) | (uint32_t(tile->Land) << 8) | tile->OverlayData));
    }
    out.terrain = finish();
    auto random = Scen->RandomNumber;
    for (int i = 0; i < 8; ++i) values.push_back(random());
    out.random = finish();
}
} // namespace

bool private_link(int fd)
{
    int type;
    socklen_t n = sizeof(type);
    if (fd <= 2 || !unnamed(fd, false) || !unnamed(fd, true) ||
        getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &n) != 0 || type != SOCK_STREAM) return false;
#ifdef SO_NOSIGPIPE
    int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes) != 0) return false;
#endif
    link_fd = fd;
    seat = -1;
    return true;
}

bool sync_reset(int fd, int seed)
{
    Header mine{}, other{};
    mine.phase = reset;
    mine.argument = seed;
    return fd >= 0 && fd == link_fd && seed >= 0 &&
           exchange(mine, other, Clock::now() + std::chrono::seconds(30));
}

bool battle_frame(int fd, int remaining, bool& running)
{
    const bool paired = fd >= 0;
    if (TrialLocalOrders || (paired && (fd != link_fd || seat < 0))) return false;
    struct ClearHook {
        ~ClearHook() { TrialLocalOrders = nullptr; }
    } clear;
    if (paired) {
        ticks = remaining;
        synchronized = false;
        TrialLocalOrders = [] { return synchronized = exchange_orders(); };
    } else {
        TrialLocalOrders = discard_obsolete_orders;
    }
    running = !Main_Loop();
    return !paired || synchronized;
}

const char* check_position(int fd)
{
    if (fd < 0 || fd != link_fd || !Scen || Houses.Count() < 2) return "peer_disconnected";
    Header mine{}, other{};
    mine.phase = position;
    snapshot(mine);
    if (!exchange(mine, other, Clock::now() + std::chrono::seconds(30))) return "peer_disconnected";
    const char* detail = mine.houses != other.houses ? "economy" :
                         mine.objects != other.objects ? "units" :
                         mine.production != other.production ? "production" :
                         mine.terrain != other.terrain ? "terrain" :
                         mine.random != other.random ? "rng" : nullptr;
    if (!detail) return nullptr;
    std::fprintf(stderr, "ra2: skirmish peers disagree at frame %d (%s)\n", int(Frame), detail);
    return "desync";
}
} // namespace ra2::bot
