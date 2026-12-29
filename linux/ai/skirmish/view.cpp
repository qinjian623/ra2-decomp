// SPDX-License-Identifier: GPL-3.0-or-later
#include "view.h"
#include <charconv>
#include <ostream>
#include <string_view>
#include <unordered_map>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "detected.hh"
#include "house.h"
#include "houstype.h"
#include "scenario.h"
#include "techno.h"
#include "unit.h"
#include "unittype.h"
#include "builtype.h"
#include "event.h"
#include "queue.h"

namespace ra2::bot {
namespace {
struct Handle {
    int id = 0;
    bool mine = false;
    bool present = false;
};

// Engine identifiers stay private. Do not keep object pointers across ticks.
std::unordered_map<int, Handle> handles;
int next_id = 1;
int last_frame = -1;
const HouseClass* player = nullptr;

bool active()
{
    return Scen && PlayerPtr && !PlayerPtr->IsDefeated && PlayerPtr->Is_Player_Control();
}

bool live(const TechnoClass* object)
{
    if (!object || !object->House || !object->IsActive || object->IsInLimbo || object->Transporter ||
        object->Strength <= 0 || object->IsSinking || object->IsCrashing) return false;
    const auto type = object->Fetch_RTTI();
    return (type == RTTI_UNIT || type == RTTI_INFANTRY || type == RTTI_AIRCRAFT || type == RTTI_BUILDING)
        && Map.In_Radar(object->Center_Coord());
}

bool detected(const TechnoClass* object)
{
    if (!object->IsDiscoveredByPlayer || PlayerPtr->Is_Ally(object->House) ||
        object->House->Class->IsMultiplayPassive) return false;
    // Headless games can bypass the shroud check in Is_Radar_Visible.
    auto pos = object->Center_Coord();
    if (object->Fetch_RTTI() == RTTI_AIRCRAFT || object->In_Air()) pos.Z = Map.Get_Height_GL(pos);
    if (Map.Is_Shrouded(pos) || (Scen->Special.IsFogOfWar && Map.Is_Fogged(pos))) return false;
    DetectedType how = DETECTED_NONE;
    return object->Is_Radar_Visible(how) && how != DETECTED_SUBTERRANEAN &&
           object->Visual_Character(true, PlayerPtr) != VISUAL_HIDDEN &&
           object->IsClearlyVisibleTo(PlayerPtr) && !object->IsDisguisedAs(PlayerPtr);
}

TechnoClass* lookup(int id, bool mine)
{
    if (id <= 0 || player != PlayerPtr || Frame != last_frame) return nullptr;
    for (int i = 0; i < Technos.Count(); ++i) {
        auto* object = Technos[i];
        if (!live(object) || (object->House == PlayerPtr) != mine) continue;
        const auto it = handles.find(object->Fetch_ID());
        if (it == handles.end() || it->second.id != id || it->second.mine != mine) continue;
        return mine || detected(object) ? object : nullptr;
    }
    return nullptr;
}

const char* kind(const TechnoClass* object)
{
    if (object->Fetch_RTTI() == RTTI_BUILDING) return "building";
    if (object->Fetch_RTTI() == RTTI_INFANTRY) return "infantry";
    if (object->Fetch_RTTI() == RTTI_AIRCRAFT) return "aircraft";
    const auto* type = static_cast<const UnitClass*>(object)->Class;
    if (type->DeploysInto && type->DeploysInto->IsConstructionYard) return "mcv";
    return type->Harvester ? "harvester" : "vehicle";
}

bool controllable(const TechnoClass* unit)
{
    return unit && unit->Is_Foot() && !unit->IsTethered && !unit->Berzerk &&
           unit->CanBeSelectedNow() && unit->Can_Player_Move();
}

void objects(std::ostream& out, bool mine)
{
    if (!active() || player != PlayerPtr || Frame != last_frame) return;
    bool comma = false;
    for (int i = 0; i < Technos.Count(); ++i) {
        const auto* object = Technos[i];
        if (!live(object) || (object->House == PlayerPtr) != mine) continue;
        const auto it = handles.find(object->Fetch_ID());
        if (it == handles.end() || it->second.mine != mine || (!mine && !detected(object))) continue;
        if (comma) out << ',';
        comma = true;
        const auto p = object->Center_Coord().As_Cell();
        out << "{\"id\":" << it->second.id << ",\"name\":\"";
        for (const char* s = object->Techno_Type_Class()->Name(); *s; ++s) {
            if (*s == '"' || *s == '\\') out << '\\';
            out << (*s >= ' ' && *s <= '~' ? *s : '?');
        }
        out << "\",\"kind\":\"" << kind(object) << "\",\"x\":" << p.X << ",\"y\":" << p.Y;
        if (mine) {
            out << ",\"hp\":" << object->Strength << ",\"mission\":" << int(object->Get_Mission())
                << ",\"armed\":" << (object->Is_Weapon_Equipped() ? "true" : "false")
                << ",\"controllable\":" << (controllable(object) ? "true" : "false");
        } else {
            // Only the color of a visible health bar. No enemy orders, exact
            // hit points, weapon state, queue or resources go to the policy.
            const char* color = object->Is_Red_HP() ? "red" : object->Is_Yellow_HP() ? "yellow" : "green";
            out << ",\"health\":\"" << color << "\",\"airborne\":"
                << (object->In_Air() ? "true" : "false");
        }
        out << '}';
    }
}

struct Line {
    std::string_view rest;

    std::string_view word()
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
};

bool on_map(int x, int y)
{
    // Cell narrows to short. Check before constructing it, and do not probe
    // terrain height or passability when scouting unexplored locations.
    if (x < 0 || y < 0 || x >= MAP_CELL_W || y >= MAP_CELL_H) return false;
    const Cell p(x, y);
    return Map.In_Radar(p) && Map.Is_Valid(p) && Map.In_Local_Radar(p, false);
}
} // namespace

void refresh_view()
{
    if (!active() || player != PlayerPtr || Frame < last_frame || Frame > last_frame + 1)
        handles.clear();
    player = PlayerPtr;
    last_frame = Frame;
    if (!active()) return;
    for (auto& pair : handles) pair.second.present = false;
    for (int i = 0; i < Technos.Count(); ++i) {
        const auto* object = Technos[i];
        if (!live(object)) continue;
        const bool mine = object->House == PlayerPtr;
        if (!mine && !detected(object)) continue;
        auto& handle = handles[object->Fetch_ID()];
        if (!handle.id || handle.mine != mine) handle = {next_id++, mine, true};
        handle.present = true;
    }
    for (auto it = handles.begin(); it != handles.end();) {
        if (!it->second.present) it = handles.erase(it);
        else ++it;
    }
}

void write_view(std::ostream& out)
{
    out << "{\"input_locked\":" << (Scen->IsInputLocked ? "true" : "false") << ",\"own\":[";
    objects(out, true);
    out << "],\"contacts\":[";
    objects(out, false);
    out << "],\"money\":" << (PlayerPtr ? PlayerPtr->Available_Money() : 0)
        << ",\"power\":" << (PlayerPtr ? PlayerPtr->Power : 0)
        << ",\"drain\":" << (PlayerPtr ? PlayerPtr->Drain : 0) << '}';
}

const char* command(const std::string& line)
{
    if (!GameActive || ScenarioInit || !active()) return "not_active";
    Line input{line};
    const auto cmd = input.word();
    const bool moving = cmd == "move" || cmd == "attack_move";
    if (!moving && cmd != "deploy" && cmd != "stop" && cmd != "attack") return "invalid_command";
    int id = 0, contact = 0, x = 0, y = 0;
    if (!input.number(id) || (moving && (!input.number(x) || !input.number(y))) ||
        (cmd == "attack" && !input.number(contact)) || !input.word().empty()) return "invalid_arguments";
    auto* unit = lookup(id, true);
    if (!controllable(unit)) return "invalid_unit";
    if (OutList.Count >= MAX_EVENTS || DoList.Count + OutList.Count >= MAX_EVENTS * 128)
        return "queue_full";
    if (cmd == "deploy" || cmd == "stop") {
        if (cmd == "deploy" && (!unit->Can_Attack_Now() || !unit->Can_Deploy_Now() ||
                                unit->Get_Mission() == MISSION_UNLOAD)) return "cannot_deploy";
        const auto type = cmd == "deploy" ? EventClass::DEPLOY : EventClass::IDLE;
        return OutList.Add(EventClass(PlayerPtr->HeapID, type, TargetClass(unit))) ? nullptr : "queue_full";
    }

    TargetClass target, destination;
    MissionType mission;
    if (moving) {
        if (!on_map(x, y)) return "out_of_bounds";
        if (unit->DirectRockerLinkedUnit && !unit->Techno_Type_Class()->Pushy) return "immobilized";
        if (cmd == "attack_move" && (!unit->Can_Player_Fire() || !unit->CanAttackOnTheMove()))
            return "cannot_attack_move";
        // Resolve terrain, bridges and MoveToShroud through the ordinary
        // ground-click code. The adjusted destination stays inside the game.
        const Cell cell = static_cast<FootClass*>(unit)->Move_Order(Cell(x, y), false);
        if (cell == CELL_NONE) return "cannot_move";
        mission = cmd == "move" ? MISSION_MOVE : MISSION_ATTACK_MOVE;
        destination = TargetClass(cell);
    } else {
        auto* enemy = lookup(contact, false);
        if (!enemy) return "unknown_contact";
        // Use the regular attack cursor, without any keyboard force modifiers.
        if (!unit->Can_Player_Fire() || !unit->Can_Attack_Now() ||
            unit->What_Action(enemy, true) != ACTION_ATTACK) return "cannot_attack";
        mission = MISSION_ATTACK;
        target = TargetClass(enemy);
    }
    return Queue_Mission(TargetClass(unit), mission, target, destination) ? nullptr : "queue_full";
}
} // namespace ra2::bot
