// SPDX-License-Identifier: GPL-3.0-or-later
#include "production.h"
#include <algorithm>
#include <ostream>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "house.h"
#include "scenario.h"
#include "unittype.h"
#include "infatype.h"
#include "airctype.h"
#include "building.h"
#include "builtype.h"
#include "factory.h"
#include "event.h"
#include "queue.h"
#include "rules.h"
#include "_rules.h"

namespace ra2::bot {
namespace {
// Resolve the installed rules every time. A scenario reload replaces the types.
template<class F> void each_type(F visit)
{
    auto list = [&](auto& types) {
        for (int i = 0; i < types.Count(); ++i)
            if (types[i]) visit(types[i]);
    };
    list(BuildingTypes);
    list(UnitTypes);
    list(InfantryTypes);
    list(AircraftTypes);
}

bool identifier(const char* name)
{
    if (!name || !*name) return false;
    for (; *name; ++name) {
        const char c = *name;
        if (!(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
            !(c >= '0' && c <= '9') && c != '_' && c != '-') return false;
    }
    return true;
}

bool active()
{
    return GameActive && Scen && !ScenarioInit && PlayerPtr && PlayerPtr->Is_Player_Control() &&
           PlayerPtr->IsHuman && !PlayerPtr->IsDefeated;
}

bool room()
{
    return OutList.Count < MAX_EVENTS && OutList.Count + DoList.Count < MAX_EVENTS * 128;
}

FactoryClass* factory(const TechnoTypeClass* type)
{
    const auto kind = type->Fetch_RTTI();
    const int category = kind == RTTI_BUILDINGTYPE ? static_cast<const BuildingTypeClass*>(type)->BuildCat : 0;
    return PlayerPtr->Fetch_Factory(kind, type->Naval, category);
}

const TechnoTypeClass* current(FactoryClass* f)
{
    const auto* object = f ? f->Get_Object() : nullptr;
    return object ? object->Techno_Type_Class() : nullptr;
}

const BuildingTypeClass* ready()
{
    for (auto* f : {PlayerPtr->BuildingFactory, PlayerPtr->Primary_ForDefenses}) {
        if (!f || !f->Has_Completed()) continue;
        const auto* type = current(f);
        if (type && type->Fetch_RTTI() == RTTI_BUILDINGTYPE)
            return static_cast<const BuildingTypeClass*>(type);
    }
    return nullptr;
}

void write_name(std::ostream& out, const TechnoTypeClass* type)
{
    if (type && identifier(type->Name())) out << '"' << type->Name() << '"';
    else out << "null";
}

bool available(const TechnoTypeClass* type)
{
    if (!identifier(type->Name()) || PlayerPtr->Can_Build(type, false, true) <= 0 ||
        !type->Who_Can_Build_Me(false, true, true, PlayerPtr) || PlayerPtr->FUN_0050B370(type)) return false;
    auto* f = factory(type);
    if (type->Fetch_RTTI() == RTTI_BUILDINGTYPE)
        return !f || !f->Has_Production_Target();
    if (!f || !f->Has_Production_Target()) return true;
    int total = 0;
    each_type([&](const TechnoTypeClass* other) {
        if (factory(other) == f) total += f->Total(other);
    });
    return total <= Rule->MaximumQueuedObjects;
}

// Until Queue_AI runs a second order would still see the old factory state.
bool pending(const TechnoTypeClass* type)
{
    const auto kind = type->Fetch_RTTI();
    for (int i = 0; i < OutList.Count; ++i) {
        const auto& event = OutList[i];
        if (event.ID != PlayerPtr->HeapID || event.Type != EventClass::PRODUCE ||
            event.Data.Specific.Type != kind) continue;
        if (kind == RTTI_BUILDINGTYPE) {
            const int id = event.Data.Specific.ID;
            if (id < 0 || id >= BuildingTypes.Count() ||
                (BuildingTypes[id]->BuildCat == 5) == (static_cast<const BuildingTypeClass*>(type)->BuildCat == 5))
                return true;
        } else if (kind != RTTI_UNITTYPE || type->Naval == event.Data.Specific.IsNaval) return true;
    }
    return false;
}

const char* pending_placement()
{
    // A second command in the same frame still sees the original ready object.
    for (int i = 0; i < OutList.Count; ++i) {
        const auto& event = OutList[i];
        if (event.ID != PlayerPtr->HeapID) continue;
        if (event.Type == EventClass::PLACE &&
            (event.Data.Place.Type == RTTI_BUILDING || event.Data.Place.Type == RTTI_BUILDINGTYPE))
            return "place_pending";
        if ((event.Type == EventClass::ABANDON || event.Type == EventClass::ABANDON_ALL) &&
            (event.Data.Specific.Type == RTTI_BUILDINGTYPE || event.Data.Specific.Type == RTTI_BUILDING))
            return "cancel_pending";
    }
    return nullptr;
}

bool visible(int x, int y)
{
    if (x < 0 || y < 0 || x >= MAP_CELL_W || y >= MAP_CELL_H) return false;
    const Cell p(x, y);
    if (!Map.In_Radar(p) || !Map.Is_Valid(p) || !Map.In_Local_Radar(p, false)) return false;
    const auto coord = Map[p].Cell_Coord();
    return !Map.Is_Shrouded(coord) && (!Scen->Special.IsFogOfWar || !Map.Is_Fogged(coord));
}

bool surveyed(int x, int y)
{
    if (!visible(x, y)) return false;
    // Match write_survey's height and bridge visibility checks.
    const auto& cell = Map[Cell(x, y)];
    if (cell.IsUnderBridge) {
        auto deck = cell.Cell_Coord();
        deck.Z += BRIDGE_LEPTON_HEIGHT;
        if (Map.Is_Shrouded(deck)) return false;
    }
    return Map.In_Local_Radar(&cell, true);
}

bool legal(const BuildingTypeClass* type, int x, int y)
{
    if (!visible(x, y)) return false;
    // Check the complete foundation and any extra occupied cells before the
    // engine tests terrain, obstructions and distance from the player's base.
    for (int dx = 0; dx < type->Width(); ++dx)
        for (int dy = 0; dy < type->Height(); ++dy)
            if (!visible(x + dx, y + dy)) return false;
    const auto* footprint = type->Occupy_List(true);
    if (!footprint || *footprint == REFRESH_EOL) return false;
    for (const auto* p = footprint; *p != REFRESH_EOL; ++p)
        if (!visible(x + p->X, y + p->Y)) return false;
    const Cell cell(x, y);
    return type->Legal_Placement(cell, PlayerPtr) &&
           Map.Passes_Proximity_Check(type, PlayerPtr->HeapID, footprint, cell);
}

bool vehicle_exit(const BuildingTypeClass* type)
{
    return !type->Naval && (type->IsDockUnload || type->IsWeaponsFactory);
}

bool shipyard(const BuildingTypeClass* type)
{
    return type->Naval && type->ToBuild == RTTI_UNITTYPE;
}

// Ships exit towards the rally point or use nearby open water. Prefer room
// around the foundation without consulting water zones outside player vision.
int shore_penalty(const BuildingTypeClass* type, int x, int y)
{
    const int width = type->Width(), height = type->Height(false);
    int blocked = 0;
    for (int i = x - 1; i <= x + width; ++i)
        for (int j = y - 1; j <= y + height; ++j) {
            if (i != x - 1 && i != x + width && j != y - 1 && j != y + height) continue;
            if (!visible(i, j) || Map[Cell(i, j)].Land_Type() != LAND_WATER ||
                !Map[Cell(i, j)].Is_Clear_To_Move(SPEED_FLOAT, true, true, -1, MZONE_WATER))
                ++blocked;
        }
    return blocked;
}

// The refinery's unload order and the land factory's exit lead out of
// their +X side. Reserve the approach for vehicles in either build order.
int placement_penalty(const BuildingTypeClass* type, int x, int y)
{
    const int width = type->Width(), height = type->Height();
    const Cell exit(x + width, y + 1);
    if (vehicle_exit(type) && (!visible(exit.X, exit.Y) ||
        !Map[exit].Is_Clear_To_Move(SPEED_TRACK, true, true, -1, MZONE_NORMAL, Map[Cell(x, y)].Height)))
        return -1;
    int touching = 0;
    const auto& buildings = PlayerPtr->Buildings;
    for (int k = 0; k < buildings.Count(); ++k) {
        const auto* other = buildings[k];
        if (!other || other->IsInLimbo) continue;
        const auto p = other->Get_Cell();
        const int right = p.X + other->Class->Width(), bottom = p.Y + other->Class->Height();
        if (vehicle_exit(other->Class) && x <= right && right < x + width &&
            y <= p.Y + 1 && p.Y + 1 < y + height) return -1;
        if (p.X <= x + width && right >= x && p.Y <= y + height && bottom >= y) ++touching;
    }
    if (!type->IsDockUnload) return touching;
    // Prefer a short trip to a nearby *visible* ore field.
    constexpr int radius = 12;
    int distance = radius * radius;
    for (int dx = -radius; dx <= radius; ++dx)
        for (int dy = -radius; dy <= radius; ++dy) {
            const int squared = dx * dx + dy * dy;
            if (squared >= distance || !visible(exit.X + dx, exit.Y + dy)) continue;
            const auto& cell = Map[Cell(exit.X + dx, exit.Y + dy)];
            if (cell.Land == LAND_TIBERIUM && cell.OverlayData) distance = squared;
        }
    return distance + 4 * touching;
}

bool choose(const BuildingTypeClass* type, int& x, int& y, bool any_legal = false,
            const Cell* towards = nullptr)
{
    // Search within build range of owned base buildings.
    const int width = type->Width(), height = type->Height();
    const int distance = std::clamp(type->Adjacent, 0, MAP_CELL_W);
    const bool naval = shipyard(type);
    int best = -1;
    const auto& buildings = PlayerPtr->Buildings;
    for (int n = 0; n < buildings.Count(); ++n) {
        const auto* base = buildings[n];
        if (!base || base->IsInLimbo || !base->Class->IsBase) continue;
        const auto origin = base->Get_Cell();
        for (int i = origin.X - width - distance; i <= origin.X + base->Class->Width() + distance; ++i)
            for (int j = origin.Y - height - distance; j <= origin.Y + base->Class->Height() + distance; ++j) {
                if (!legal(type, i, j)) continue;
                int penalty = any_legal ? 0 :
                    (naval ? shore_penalty(type, i, j) : placement_penalty(type, i, j));
                if (penalty < 0) continue;
                if (towards) {
                    // Center_Coord in half-cells keeps even-sized foundations
                    // symmetric and weights squared distance by four.
                    const int dx = 2 * (i - towards->X) + width - 1;
                    const int dy = 2 * (j - towards->Y) + height - 1;
                    penalty += dx * dx + dy * dy;
                }
                if (best < 0 || penalty < best) {
                    x = i;
                    y = j;
                    best = penalty;
                    if (!best) return true;
                }
            }
    }
    return best >= 0;
}
} // namespace

void write_sites(std::ostream& out)
{
    out << '{';
    bool first = true;
    if (active() && !Scen->IsInputLocked && room()) {
        for (int i = 0; i < BuildingTypes.Count(); ++i) {
            const auto* type = BuildingTypes[i];
            if (!type || !shipyard(type) || !available(type) || pending(type)) continue;
            int x, y;
            if (!choose(type, x, y)) continue;
            if (!first) out << ',';
            first = false;
            write_name(out, type);
            out << ":[" << x << ',' << y << ']';
        }
    }
    out << '}';
}

void write_production(std::ostream& out)
{
    const bool live = active();
    out << "{\"ready\":";
    write_name(out, live ? ready() : nullptr);
    out << ",\"available\":[";
    bool first = true;
    if (live) each_type([&](const TechnoTypeClass* type) {
        if (!available(type) || pending(type)) return;
        if (!first) out << ',';
        first = false;
        write_name(out, type);
    });
    out << "],\"busy\":{\"building\":";
    write_name(out, live ? current(PlayerPtr->BuildingFactory) : nullptr);
    out << ",\"unit\":";
    write_name(out, live ? current(PlayerPtr->UnitFactory) : nullptr);
    out << ",\"infantry\":";
    write_name(out, live ? current(PlayerPtr->InfantryFactory) : nullptr);
    out << ",\"defense\":";
    write_name(out, live ? current(PlayerPtr->Primary_ForDefenses) : nullptr);
    out << ",\"naval\":";
    write_name(out, live ? current(PlayerPtr->Primary_ForShips) : nullptr);
    out << ",\"aircraft\":";
    write_name(out, live ? current(PlayerPtr->AircraftFactory) : nullptr);
    out << "}}";
}

const char* produce(const std::string& name)
{
    if (!active()) return "not_active";
    const TechnoTypeClass* type = nullptr;
    each_type([&](const TechnoTypeClass* candidate) {
        if (!type && name == candidate->Name()) type = candidate;
    });
    if (!type) return "unknown_type";
    if (!available(type)) return "cannot_produce";
    if (pending(type)) return "order_pending";
    if (!room()) return "queue_full";
    if (type->Fetch_RTTI() == RTTI_BUILDINGTYPE) {
        const auto* building = static_cast<const BuildingTypeClass*>(type);
        int x, y;
        if (shipyard(building) && !choose(building, x, y, true)) return "no_site";
    }
    return OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::PRODUCE, type->Fetch_RTTI(),
                                  type->Fetch_Heap_ID(), type->Naval)) ? nullptr : "queue_full";
}

static const char* queue_placement(int x, int y, const Cell* towards)
{
    const auto* type = ready();
    if (!type) return "not_ready";
    if (!type->Who_Can_Build_Me(false, false, false, PlayerPtr)) return "no_builder";
    if (const auto* error = pending_placement()) return error;
    if (!room()) return "queue_full";
    if (x == -1 && y == -1) {
        if (!choose(type, x, y, false, towards)) return "no_site";
    } else if (!legal(type, x, y)) return "invalid_site";
    return OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::PLACE, RTTI_BUILDING,
                                  type->Fetch_Heap_ID(), type->Naval, Cell(x, y))) ? nullptr : "queue_full";
}

const char* place(int x, int y)
{
    if (!active()) return "not_active";
    return queue_placement(x, y, nullptr);
}

const char* place_near(int x, int y)
{
    if (!active()) return "not_active";
    if (!surveyed(x, y)) return "not_visible";
    const Cell target(x, y);
    return queue_placement(-1, -1, &target);
}

const char* cancel_ready()
{
    if (!active()) return "not_active";
    const auto* type = ready();
    if (!type) return "not_ready";
    if (const auto* error = pending_placement()) return error;
    if (!room()) return "queue_full";
    const int id = type->Fetch_Heap_ID();
    auto* f = factory(type);
    if (id < 0 || id >= BuildingTypes.Count() || BuildingTypes[id] != type ||
        !f || f->Get_House() != PlayerPtr || !f->Has_Completed() || f->Is_Building() ||
        current(f) != type || f->Get_Object()->House != PlayerPtr) return "not_ready";
    // Use the same exit checks as automatic placement. Otherwise a finished
    // building could stay stuck when all legal sites block vehicle exits.
    int x, y;
    if (choose(type, x, y)) return "site_available";
    // Same single-item right click as the sidebar. The engine checks the
    // factory's BuildCat and object ID again and refunds the paid balance.
    return OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::ABANDON, RTTI_BUILDINGTYPE,
                                  id, type->Naval)) ? nullptr : "queue_full";
}
} // namespace ra2::bot
