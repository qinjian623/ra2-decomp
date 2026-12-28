// SPDX-License-Identifier: GPL-3.0-or-later
#include "orders.h"
#include "vision.h"
#include "../native/base_mission_test.h"
#include <charconv>
#include <ostream>
#include <string_view>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "house.h"
#include "unit.h"
#include "unittype.h"
#include "event.h"
#include "queue.h"
#include "rules.h"
#include "_rules.h"

namespace ra2::ai {
namespace {
using factory::Item;
using factory::Phase;
using std::string_view;

constexpr const char* items[] = {
    "barracks", "workshop", "infantry", "vehicle", "refinery", "power", "harvester"
};
constexpr const char* phases[] = {
    "locked", "available", "working", "funds", "paused", "ready", "queued"
};
constexpr int item_count = sizeof(items) / sizeof(items[0]);
static_assert(item_count == int(Item::harvester) + 1);
static_assert(sizeof(phases) / sizeof(phases[0]) == int(Phase::queued) + 1);

struct Line {
    string_view rest;

    string_view word()
    {
        while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
        const auto token = rest.substr(0, rest.find_first_of(" \t"));
        rest.remove_prefix(token.size());
        return token;
    }

    bool number(int& n)
    {
        const auto token = word();
        if (token.empty() || token.front() < '0' || token.front() > '9') return false;
        const auto* end = token.data() + token.size();
        const auto result = std::from_chars(token.data(), end, n);
        return result.ec == std::errc{} && result.ptr == end;
    }

    bool done() { return word().empty(); }
};

bool room(int count = 1)
{
    return count <= MAX_EVENTS - OutList.Count &&
           count <= MAX_EVENTS * 128 - DoList.Count - OutList.Count;
}

bool production_full(Item item)
{
    // The factory helper sees only commands already executed. Account for
    // this step's pending orders too. Vehicles and harvesters share a queue.
    const bool infantry = item == Item::infantry;
    if (!infantry && item != Item::vehicle && item != Item::harvester) return false;
    const auto type = infantry ? RTTI_INFANTRYTYPE : RTTI_UNITTYPE;
    bool ordered[item_count]{};
    ordered[int(item)] = true;
    int total = 0;
    for (int i = 0; i < OutList.Count; ++i) {
        const auto& event = OutList[i];
        if (event.ID != PlayerPtr->HeapID || event.Type != EventClass::PRODUCE ||
            event.Data.Specific.Type != type || event.Data.Specific.IsNaval) continue;
        const auto pending = factory::product_for(type, event.Data.Specific.ID);
        if (int(pending) < item_count) ordered[int(pending)] = true;
        ++total;
    }
    if (!total) return false;
    const auto state = factory::state();
    for (Item current : {Item::infantry, Item::vehicle, Item::harvester}) {
        if ((current == Item::infantry) != infantry) continue;
        const auto& offer = state.offers[int(current)];
        total += offer.count;
        // One order resumes a suspended job without occupying a new slot.
        if (ordered[int(current)] && offer.phase == Phase::paused) --total;
    }
    // The current object is separate from the queued objects.
    return total > Rule->MaximumQueuedObjects;
}

const char* production(string_view action, string_view name)
{
    for (int i = 0; i < item_count; ++i) {
        if (items[i] != name) continue;
        if (!room()) return "queue_full";
        if (action == "cancel") return factory::cancel(Item(i)) ? nullptr : "cannot_cancel";
        if (action == "suspend") return factory::suspend(Item(i)) ? nullptr : "cannot_suspend";
        if (production_full(Item(i))) return "cannot_order";
        return factory::order(Item(i)) ? nullptr : "cannot_order";
    }
    return "invalid_item";
}

const char* place(const Vision& view, int x, int y)
{
    if (!view.on_map(x, y)) return "out_of_bounds";
    const auto state = factory::state();
    if (int(state.ready) >= item_count) return "not_ready";
    const auto& offer = state.offers[int(state.ready)];
    if (!offer.building || offer.phase != Phase::ready) return "not_ready";

    // Check sight before the factory helper inspects height, terrain or occupants.
    for (int dx = 0; dx < offer.width; ++dx)
        for (int dy = 0; dy < offer.height; ++dy)
            if (!view.visible(x + dx, y + dy)) return "not_visible";
    // The trial also checks an extra cell at the vehicle exit/unloading dock.
    if ((state.ready == Item::workshop || state.ready == Item::refinery) &&
        !view.visible(x + offer.width, y + 1)) return "not_visible";

    if (!room()) return "queue_full";
    for (int i = 0; i < OutList.Count; ++i)
        if (OutList[i].Type == EventClass::PLACE && OutList[i].ID == PlayerPtr->HeapID)
            return "placement_pending";
    return factory::place(x, y, state.ready) ? nullptr : "cannot_place";
}

const char* harvest()
{
    // The panel shortcut submits one event per harvester. Never leave half
    // the group behind if there are too few free slots for this command.
    int count = 0;
    for (int i = 0; i < Units.Count(); ++i) {
        auto* unit = Units[i];
        if (unit->House == PlayerPtr && unit->Class->Harvester && !unit->IsInLimbo && !unit->IsTethered)
            ++count;
    }
    if (!count) return "cannot_harvest";
    if (!room(count)) return "queue_full";
    return factory::harvest() ? nullptr : "cannot_harvest";
}

const char* deploy()
{
    if (!room()) return "queue_full";
    for (int i = 0; i < Units.Count(); ++i) {
        auto* unit = Units[i];
        if (unit->House != PlayerPtr || unit->IsInLimbo || unit->Strength <= 0 ||
            !unit->Class->DeploysInto || unit->Get_Mission() == MISSION_UNLOAD) continue;
        if (!can_command(unit) || !unit->Can_Deploy_Now()) return "cannot_deploy";
        return factory::deploy() ? nullptr : "cannot_deploy";
    }
    return "cannot_deploy";
}
} // namespace

bool can_command(const TechnoClass* unit)
{
    return unit && unit->House == PlayerPtr && unit->Is_Foot() && unit->IsActive &&
           !unit->IsInLimbo && unit->Strength > 0 && !unit->IsTethered &&
           !unit->Berzerk && unit->Can_Player_Move();
}

const char* issue(const Vision& view, const std::string& line)
{
    if (!GameActive || !PlayerPtr) return "not_active";
    Line input{line};
    const auto cmd = input.word();
    if (cmd == "deploy" || cmd == "harvest") {
        if (!input.done()) return "invalid_arguments";
        return cmd == "deploy" ? deploy() : harvest();
    }
    if (cmd == "order" || cmd == "suspend" || cmd == "cancel") {
        const auto name = input.word();
        if (name.empty() || !input.done()) return "invalid_arguments";
        return production(cmd, name);
    }

    const bool moving = cmd == "move" || cmd == "attack_move";
    if (!moving && cmd != "place" && cmd != "attack" && cmd != "guard" && cmd != "stop")
        return "invalid_command";
    int uid = 0, contact = 0, x = 0, y = 0;
    if (cmd != "place" && !input.number(uid)) return "invalid_arguments";
    if ((moving || cmd == "place") && (!input.number(x) || !input.number(y))) return "invalid_arguments";
    if (cmd == "attack" && !input.number(contact)) return "invalid_arguments";
    if (!input.done()) return "invalid_arguments";
    if (cmd == "place") return place(view, x, y);

    auto* unit = view.own(uid);
    if (!can_command(unit)) return "invalid_unit";
    if (!room()) return "queue_full";
    // The original stop hotkey posts IDLE, which also clears the unit's route.
    if (cmd == "stop")
        return OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::IDLE, TargetClass(unit)))
            ? nullptr : "queue_full";

    TargetClass target, destination;
    MissionType mission;
    if (moving) {
        // A player may scout unseen cells. Do not probe passability here.
        if (!view.on_map(x, y)) return "out_of_bounds";
        if (cmd == "attack_move" && (!unit->Can_Player_Fire() || !unit->CanAttackOnTheMove()))
            return "cannot_attack_move";
        mission = cmd == "move" ? MISSION_MOVE : MISSION_ATTACK_MOVE;
        destination = TargetClass(Cell(x, y));
    } else if (cmd == "attack") {
        auto* enemy = view.contact(contact);
        if (!enemy || !enemy->IsActive || enemy->IsInLimbo || enemy->Strength <= 0 ||
            !enemy->House || PlayerPtr->Is_Ally(enemy->House)) return "unknown_contact";
        if (!unit->Can_Player_Fire()) return "cannot_attack";
        mission = MISSION_ATTACK;
        target = TargetClass(enemy);
    } else {
        if (!unit->Can_Player_Fire() &&
            !(unit->Fetch_RTTI() == RTTI_UNIT && static_cast<UnitClass*>(unit)->Class->Harvester))
            return "cannot_guard";
        mission = MISSION_GUARD_AREA;
        target = TargetClass(unit->Get_Cell());
    }
    return Queue_Mission(TargetClass(unit), mission, target, destination) ? nullptr : "queue_full";
}

void write_production(std::ostream& out)
{
    // The factory state also tracks ore across the entire battlefield and
    // enemy ships. Export only the local player's production offers.
    const auto state = factory::state();
    out << "{\"ready\":";
    if (int(state.ready) < item_count) out << '"' << items[int(state.ready)] << '"';
    else out << "null";
    out << ",\"offers\":{";
    for (int i = 0; i < item_count; ++i) {
        const auto& offer = state.offers[i];
        if (i) out << ',';
        out << '"' << items[i] << "\":{\"phase\":\"" << phases[int(offer.phase)]
            << "\",\"cost\":" << offer.cost << ",\"count\":" << offer.count
            << ",\"percent\":" << offer.percent << ",\"width\":" << offer.width
            << ",\"height\":" << offer.height << ",\"building\":" << (offer.building ? "true" : "false")
            << ",\"deployed\":" << offer.deployed << '}';
    }
    out << "}}";
}
} // namespace ra2::ai
