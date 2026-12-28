// SPDX-License-Identifier: GPL-3.0-or-later
// Each process owns its shroud and validates only its local player's orders.
// The Python client creates an anonymous SOCK_SEQPACKET pair for these siblings.
// The native event format never goes through Python or a network listener.
#include "duel.h"
#include "vision.h"
#include "../native/production_mission_test.h"
#include <SDL3/SDL_stdinc.h>
#include <sys/socket.h>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "event.h"
#include "house.h"
#include "factory.h"
#include "foot.h"
#include "infatype.h"
#include "unittype.h"
#include "scenario.h"
#include "mainloop.h"
#include "queue.h"

extern bool (*TrialLocalOrders)();

namespace ra2::ai {
namespace {
int sibling, ticks;
bool synchronized;

struct Batch {
    int frame, ticks;
    EventClass events[MAX_EVENTS];
};

bool controlled(const xTargetClass& ref, int owner)
{
    if (ref.RTTI != RTTI_ABSTRACT || ref.ID < 0) return false;
    // A unit killed in the logic phase of this very frame is a legal no-op.
    const auto* unit = ref.As_Techno();
    return !unit || unit->House == Houses[owner];
}

bool valid_cell(int x, int y)
{
    return x >= 0 && x < MAP_CELL_W && y >= 0 && y < MAP_CELL_H &&
           Map.In_Radar(Cell(x, y)) && Map.Is_Valid(Cell(x, y));
}

bool cell_target(const xTargetClass& t)
{
    return t.RTTI == RTTI_CELL && valid_cell(t.ID % 1000, t.ID / 1000);
}

bool allowed(const EventClass& e, int owner)
{
    if (e.ID != owner || e.Frame > Frame || e.Frame < Frame - 1 ||
        e.Type >= EventClass::LAST_EVENT || EventClass::EventLength[e.Type] > sizeof(e.Data)) return false;
    switch (e.Type) {
    case EventClass::PRODUCE: case EventClass::SUSPEND: case EventClass::ABANDON: {
        const auto& s = e.Data.Specific;
        return !s.IsNaval && factory::product_for(s.Type, s.ID) <= factory::Item::harvester;
    }
    case EventClass::PLACE: {
        const auto& p = e.Data.Place;
        if (p.IsNaval) return false;
        if (p.Type == RTTI_BUILDING)
            return factory::product_for(RTTI_BUILDINGTYPE, p.ID) <= factory::Item::harvester &&
                   valid_cell(p.Where.X, p.Where.Y);
        // A finished vehicle or infantry unit leaves the factory automatically.
        return (p.Type == RTTI_UNIT || p.Type == RTTI_INFANTRY) && p.ID == -1 &&
               p.Where.X == CELL_NONE.X && p.Where.Y == CELL_NONE.Y;
    }
    case EventClass::DEPLOY: case EventClass::IDLE:
        return controlled(e.Data.Target.Whom, owner);
    case EventClass::ARCHIVE:
        return controlled(e.Data.NavCom.Whom, owner) &&
               (cell_target(e.Data.NavCom.Where) || e.Data.NavCom.Where.RTTI == RTTI_ABSTRACT);
    case EventClass::MEGAMISSION: {
        const auto& m = e.Data.MegaMission;
        if (!controlled(m.Whom, owner) || m.IsPlanningEvent || m.Follow.Is_Valid()) return false;
        switch (m.Mission) {
        case MISSION_MOVE: case MISSION_ATTACK_MOVE:
            return !m.Target.Is_Valid() && cell_target(m.Destination);
        case MISSION_ATTACK:
            return m.Target.RTTI == RTTI_ABSTRACT && !m.Destination.Is_Valid();
        case MISSION_GUARD_AREA:
            return cell_target(m.Target) && !m.Destination.Is_Valid();
        case MISSION_HARVEST:
            return !m.Target.Is_Valid() && !m.Destination.Is_Valid();
        default:
            return false;
        }
    }
    default:
        return false;
    }
}
} // namespace

bool private_link(int fd)
{
    sockaddr_storage addr{};
    socklen_t n = sizeof(addr);
    int type = 0;
    socklen_t size = sizeof(type);
    return fd > 2 && getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &n) == 0 &&
           addr.ss_family == AF_UNIX && n == sizeof(sa_family_t) &&
           getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) == 0 && type == SOCK_SEQPACKET;
}

static bool send_orders()
{
    // The local sidebar can place a completed unit between two decisions.
    // Exchange all local events just before the engine executes the queue.
    const int fd = sibling;
    Batch mine, other;
    std::memset(&mine, 0, sizeof(mine));
    mine.frame = Frame;
    mine.ticks = ticks;
    const int seat = PlayerPtr->HeapID;
    int sent = 0;
    for (int i = 0; i < OutList.Count; ++i) {
        const auto& src = OutList[i];
        if (src.ID != seat) continue;
        if (!allowed(src, seat)) {
            std::fprintf(stderr, "ra2: unexpected local duel order %d at frame %d\n", int(src.Type), int(Frame));
            return false;
        }
        auto& e = mine.events[sent++];
        e.Type = src.Type;
        e.ID = src.ID;
        e.Frame = src.Frame;
        std::memcpy(&e.Data, &src.Data, EventClass::EventLength[e.Type]);
        if (e.Type == EventClass::MEGAMISSION) {
            auto& m = e.Data.MegaMission;
            m.Slot = 0; // Only used for packed IPX orders.
            for (auto* t : {&m.Target, &m.Destination, &m.Follow})
                if (!t->Is_Valid()) t->ID = 0;
        }
    }
    constexpr int header = offsetof(Batch, events);
    const int size = header + sent * sizeof(EventClass);
    if (send(fd, &mine, size, MSG_NOSIGNAL) != size) return false;
    const auto bytes = recv(fd, &other, sizeof(other), MSG_TRUNC);
    if (bytes < header || bytes > int(sizeof(other)) || (bytes - header) % sizeof(EventClass) ||
        other.frame != Frame || other.ticks != ticks) return false;
    const int count = (bytes - header) / sizeof(EventClass);
    if (DoList.Count + OutList.Count + count > MAX_EVENTS * 128) return false;
    OutList.Init();
    for (int side = 0; side < 2; ++side) {
        auto& batch = side == seat ? mine : other;
        for (int i = 0; i < (side == seat ? sent : count); ++i) {
            auto& e = batch.events[i];
            if (!allowed(e, side)) return false;
            e.IsExecuted = false;
            if (!DoList.Add(e)) return false;
        }
    }
    return true;
}

bool paired_frame(int fd, int remaining, bool& running)
{
    sibling = fd;
    ticks = remaining;
    synchronized = true;
    TrialLocalOrders = [] { return synchronized = send_orders(); };
    running = !Main_Loop();
    TrialLocalOrders = nullptr;
    return synchronized;
}

const char* check_position(int fd, const Vision& vision)
{
    // Only exchange a fixed-size diagnostic checksum. Omit local fog, radar
    // contacts and selection. Sample the RNG on a copy, never on Scen.
    std::ostringstream out;
    vision.write_world(out, Frame == 0, true);
    for (int i = 0; i < 2; ++i)
        out << ' ' << Houses[i]->IsDefeated << ' ' << Houses[i]->Power << ' ' << Houses[i]->Drain;
    for (int i = 0; i < Factories.Count(); ++i) {
        auto* f = Factories[i];
        auto* pending = f->Get_Object();
        out << " f " << (f->Get_House() ? int(f->Get_House()->HeapID) : -1)
            << ' ' << (pending ? pending->Fetch_ID() : -1) << ' ' << f->Completion()
            << ' ' << f->Is_Suspended() << ' ' << f->Is_On_Hold();
        for (int j = 0; j < UnitTypes.Count(); ++j) out << ' ' << f->Total(UnitTypes[j]);
        for (int j = 0; j < InfantryTypes.Count(); ++j) out << ' ' << f->Total(InfantryTypes[j]);
    }
    for (int i = 0; i < Technos.Count(); ++i) {
        auto* t = Technos[i];
        if (t->IsInLimbo || t->Strength <= 0) continue;
        out << " t " << t->Fetch_ID() << ' ' << TargetClass(t->TarCom).Encode();
        if (t->Is_Foot()) out << ' ' << TargetClass(static_cast<FootClass*>(t)->NavCom).Encode();
    }
    auto random = Scen->RandomNumber;
    for (int i = 0; i < 4; ++i) out << ' ' << random();
    const auto s = out.str();
    const Uint32 mine[] = {Uint32(Frame), Uint32(s.size()), SDL_crc32(0, s.data(), s.size())};
    Uint32 other[3];
    if (send(fd, mine, sizeof(mine), MSG_NOSIGNAL) != sizeof(mine) ||
        recv(fd, other, sizeof(other), MSG_TRUNC) != sizeof(other)) return "peer_disconnected";
    return std::memcmp(mine, other, sizeof(mine)) == 0 ? nullptr : "desync";
}
} // namespace ra2::ai
