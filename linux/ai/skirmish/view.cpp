// SPDX-License-Identifier: GPL-3.0-or-later
#include "view.h"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iomanip>
#include <ostream>
#include <string_view>
#include <unordered_map>
#include <vector>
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
#include "infantry.h"
#include "infatype.h"
#include "weapon.h"
#include "warhead.h"
#include "revent.h"
#include "capmgr.h"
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
    int since = 0;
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

bool queue_full()
{
    return OutList.Count >= MAX_EVENTS || DoList.Count + OutList.Count >= MAX_EVENTS * 128;
}

bool deployed(const TechnoClass* unit)
{
    if (unit->Fetch_RTTI() == RTTI_INFANTRY) return static_cast<const InfantryClass*>(unit)->IsDeployed();
    return unit->Fetch_RTTI() == RTTI_UNIT && static_cast<const UnitClass*>(unit)->Deployed;
}

bool can_deploy(const TechnoClass* unit)
{
    return unit->Can_Attack_Now() && unit->Can_Deploy_Now() && unit->Get_Mission() != MISSION_UNLOAD;
}

bool can_attack(const TechnoClass* unit)
{
    return unit->Can_Player_Fire() && unit->Can_Attack_Now();
}

bool attack_cursor(const TechnoClass* unit, const TechnoClass* enemy)
{
    // FootClass::Active_Click_With uses the attack mission for the special
    // weapon cursors too. Do not apply keyboard force modifiers.
    const auto cursor = unit->What_Action(enemy, true);
    return cursor == ACTION_ATTACK || cursor == ACTION_DEMOLISH || cursor == ACTION_AIRSTRIKE ||
           cursor == ACTION_IVAN_BOMB || cursor == ACTION_SABOTAGE;
}

bool engineer(const TechnoClass* unit)
{
    return unit->Fetch_RTTI() == RTTI_INFANTRY && unit->Is_Renovator();
}

bool spy(const TechnoClass* unit)
{
    return unit->Fetch_RTTI() == RTTI_INFANTRY && static_cast<const InfantryClass*>(unit)->Class->IsAgent;
}

bool immobilized(const TechnoClass* unit)
{
    return unit->DirectRockerLinkedUnit && !unit->Techno_Type_Class()->Pushy;
}

bool carrier(const TechnoClass* unit)
{
    return unit->Fetch_RTTI() == RTTI_UNIT && unit->Techno_Type_Class()->MaxPassengers > 0;
}

bool ore_vehicle(const TechnoClass* unit)
{
    if (unit->Fetch_RTTI() != RTTI_UNIT) return false;
    const auto* type = static_cast<const UnitClass*>(unit)->Class;
    return type->Harvester || (type->ResourceDestination && type->ResourceGatherer);
}

bool enter_cursor(const TechnoClass* unit, const TechnoClass* vehicle)
{
    return unit->Fetch_RTTI() == RTTI_INFANTRY && carrier(vehicle) && !immobilized(unit) &&
           unit->What_Action(vehicle, true) == ACTION_ENTER;
}

bool disguise_cursor(const TechnoClass* unit, TechnoClass* enemy)
{
    if (!spy(unit) || enemy->Fetch_RTTI() != RTTI_INFANTRY || !can_attack(unit) ||
        !attack_cursor(unit, enemy)) return false;
    const auto slot = unit->What_Weapon_Should_I_Use(enemy);
    if (slot < 0 || slot >= TechnoTypeClass::MAX_WEAPONS) return false;
    const auto* data = unit->Get_Class_Weapon_Data(slot);
    return data && data->Weapon && data->Weapon->WarheadPtr && data->Weapon->WarheadPtr->MakesDisguise;
}

bool infiltrate_cursor(const TechnoClass* unit, const TechnoClass* enemy)
{
    return spy(unit) && enemy->Fetch_RTTI() == RTTI_BUILDING && !immobilized(unit) &&
           static_cast<const BuildingTypeClass*>(enemy->Techno_Type_Class())->Spyable &&
           unit->What_Action(enemy, true) == ACTION_CAPTURE;
}

bool capture_cursor(const TechnoClass* unit, const TechnoClass* enemy)
{
    if (!engineer(unit) || enemy->Fetch_RTTI() != RTTI_BUILDING || immobilized(unit)) return false;
    // InfantryClass::Active_Click_With routes both cursors to MISSION_CAPTURE.
    const auto action = unit->What_Action(enemy, true);
    return action == ACTION_CAPTURE || action == ACTION_DAMAGE;
}

struct Entry {
    TechnoClass* object;
    int id;
    int since;
};
using Entries = std::vector<Entry>;

template<class Visit> void passengers(const TechnoClass* vehicle, Visit visit)
{
    // A passenger remains ours but cannot receive ground orders while
    // inside. Preserve its existing handle and never expose foreign cargo.
    auto* rider = static_cast<ObjectClass*>(vehicle->Cargo.Attached_Object());
    for (int i = 0; rider && i < vehicle->Cargo.How_Many(); ++i, rider = rider->Next) {
        if (!rider->Is_Foot()) continue;
        const auto* foot = static_cast<const FootClass*>(rider);
        if (foot->House != PlayerPtr || foot->Transporter != vehicle) continue;
        auto it = handles.find(foot->Fetch_ID());
        if (it != handles.end() && it->second.mine) visit(it->second);
    }
}

template<class Cursor> void choices(std::ostream& out, const TechnoClass* unit, const Entries& list,
                                    bool enabled, Cursor cursor)
{
    out << '[';
    bool first = true;
    if (enabled) {
        for (const auto& e : list) {
            if (!cursor(unit, e.object)) continue;
            if (!first) out << ',';
            first = false;
            out << e.id;
        }
    }
    out << ']';
}

void collect(Entries& own, Entries& contacts)
{
    if (!active() || player != PlayerPtr || Frame != last_frame) return;
    for (int i = 0; i < Technos.Count(); ++i) {
        auto* object = Technos[i];
        if (!live(object)) continue;
        const bool mine = object->House == PlayerPtr;
        const auto it = handles.find(object->Fetch_ID());
        if (it == handles.end() || it->second.mine != mine || (!mine && !detected(object))) continue;
        (mine ? own : contacts).push_back({object, it->second.id, it->second.since});
    }
}

void write_targets(std::ostream& out, const TechnoClass* unit, const Entries& contacts)
{
    bool comma = false;
    for (const auto& enemy : contacts) {
        if (!attack_cursor(unit, enemy.object)) continue;
        if (comma) out << ',';
        comma = true;
        out << '[' << enemy.id << ',' << unit->What_Weapon_Should_I_Use(enemy.object) << ']';
    }
}

void objects(std::ostream& out, const Entries& list, const Entries* contacts = nullptr)
{
    const bool unlocked = GameActive && !ScenarioInit && !Scen->IsInputLocked && !queue_full();
    bool comma = false;
    for (const auto& entry : list) {
        const auto* object = entry.object;
        if (comma) out << ',';
        comma = true;
        const auto p = object->Center_Coord().As_Cell();
        out << "{\"id\":" << entry.id << ",\"name\":\"";
        for (const char* s = object->Techno_Type_Class()->Name(); *s; ++s) {
            if (*s == '"' || *s == '\\') out << '\\';
            out << (*s >= ' ' && *s <= '~' ? *s : '?');
        }
        out << "\",\"kind\":\"" << kind(object) << "\",\"x\":" << p.X << ",\"y\":" << p.Y;
        if (contacts) {
            const bool control = controllable(object);
            // A captured unit must not disclose shots fired before it joined us.
            const int shot = object->LastFireBulletFrame;
            int target = 0;
            if (object->TarCom)
                for (const auto& e : *contacts)
                    if (object->TarCom == e.object) {
                        target = e.id;
                        break;
                    }
            out << ",\"hp\":" << object->Strength << ",\"mission\":" << int(object->Get_Mission())
                << ",\"armed\":" << (object->Is_Weapon_Equipped() ? "true" : "false")
                << ",\"controllable\":" << (control ? "true" : "false")
                << ",\"elite\":" << (object->Veterancy.Is_Elite() ? "true" : "false")
                << ",\"veteran\":" << (object->Veterancy.Is_Veteran() ? "true" : "false")
                << ",\"deployed\":" << (deployed(object) ? "true" : "false")
                << ",\"can_deploy\":" << (control && unlocked && can_deploy(object) ? "true" : "false")
                << ",\"controlled\":" << (object->CaptureManager ? object->CaptureManager->GetControlledCount() : 0)
                << ",\"last_shot\":" << (shot >= entry.since ? shot : -1)
                << ",\"reload\":" << object->Arm.Value() << ",\"burst_index\":" << object->BurstIndex
                << ",\"target\":" << (target ? std::to_string(target) : "null")
                << ",\"ammo\":" << object->Ammo << ",\"targets\":[";
            if (control && unlocked && !contacts->empty() && can_attack(object))
                write_targets(out, object, *contacts);
            out << ']';
            if (ore_vehicle(object)) {
                out << ",\"load\":" << object->Storage.Get_Total_Amount()
                    << ",\"capacity\":" << object->Techno_Type_Class()->Capacity;
            }
            if (object->Fetch_RTTI() == RTTI_INFANTRY) {
                out << ",\"transports\":";
                choices(out, object, list, control && unlocked, enter_cursor);
            }
            if (carrier(object)) {
                const auto* car = static_cast<const UnitClass*>(object);
                out << ",\"moving\":" << (car->Locomotion->Is_Moving() ? "true" : "false")
                    << ",\"passengers\":[";
                bool first = true;
                passengers(object, [&](const Handle& child) {
                    if (!first) out << ',';
                    first = false;
                    out << child.id;
                });
                out << ']';
            }
            if (engineer(object)) {
                out << ",\"captures\":";
                choices(out, object, *contacts, control && unlocked, capture_cursor);
            }
            if (spy(object)) {
                // A newly trained spy can already wear a friendly disguise.
                // Only report a costume copied from another army.
                const bool copied = object->IsDisguised() && object->GetDisguiseHouse(true) &&
                                    object->GetDisguiseHouse(true) != PlayerPtr;
                const auto* disguise = copied ? object->GetDisguise(true) : nullptr;
                out << ",\"disguise\":";
                if (disguise) out << std::quoted(disguise->Name());
                else out << "null";
                out << ",\"disguises\":";
                choices(out, object, *contacts, control && unlocked, disguise_cursor);
                out << ",\"infiltrates\":";
                choices(out, object, *contacts, control && unlocked, infiltrate_cursor);
            }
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

// Only called after on_map. Use the same height projection as the mouse and
// check both the ground and the deck before reporting a raised bridge.
bool visible_cell(const CellClass& cell)
{
    auto pos = cell.Cell_Coord();
    if (Map.Is_Shrouded(pos) || (Scen->Special.IsFogOfWar && Map.Is_Fogged(pos))) return false;
    if (cell.IsUnderBridge) {
        pos.Z += BRIDGE_LEPTON_HEIGHT;
        if (Map.Is_Shrouded(pos)) return false;
    }
    return Map.In_Local_Radar(&cell, true);
}

int ore_kind(const CellClass& cell)
{
    // Reduce_Tiberium(1) transfers one OverlayData level to vehicle storage.
    // The overlay can remain present at level zero until another harvest attempt.
    if (cell.Land_Type() != LAND_TIBERIUM || !cell.OverlayData) return TIBERIUM_NONE;
    return int(cell.Tiberium_Type_Here());
}

std::string_view surface(const CellClass& cell)
{
    // Occupation flags, movement zones and pathfinding can include units the
    // player cannot see. Only use the terrain and the rules' movement costs.
    if (cell.IsUnderBridge && cell.IsBridgeTraversable) return "bridge";
    const auto land = cell.Land_Type();
    if (land < LAND_FIRST || land >= LAND_COUNT || land == LAND_ROCK || land == LAND_WALL)
        return "blocked";
    const auto& cost = Ground[land].Cost;
    if (cost[SPEED_TRACK] > 0 || cost[SPEED_WHEEL] > 0 || cost[SPEED_FOOT] > 0) {
        if (cell.Is_Overlay_Low_Bridge() || cell.Is_Tile_Bridge() || cell.Is_Tile_Train_Bridge())
            return "bridge";
        return "land";
    }
    return cost[SPEED_FLOAT] > 0 ? "water" : "blocked";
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
        if (!handle.id || handle.mine != mine) handle = {next_id++, mine, true, Frame};
        handle.present = true;
        if (mine && carrier(object)) passengers(object, [](Handle& child) { child.present = true; });
    }
    for (auto it = handles.begin(); it != handles.end();) {
        if (!it->second.present) it = handles.erase(it);
        else ++it;
    }
}

bool camera_point(const std::string& name, int& selected, Coord& aim)
{
    Entries own, contacts;
    collect(own, contacts);
    const TechnoClass* focus = nullptr;
    int first = 0;
    for (const auto& entry : own) {
        const auto* unit = entry.object;
        if (unit->Fetch_RTTI() == RTTI_BUILDING) continue;
        if (selected && carrier(unit)) {
            bool aboard = false;
            passengers(unit, [&](const Handle& h) { if (h.id == selected) aboard = true; });
            if (aboard) {
                aim = unit->Center_Coord();
                return true;
            }
        }
        if (name != unit->Techno_Type_Class()->Name()) continue;
        if (entry.id == selected || !first || entry.id < first) {
            first = entry.id;
            focus = unit;
            if (entry.id == selected) break;
        }
    }
    selected = first;
    if (!focus) return false;
    aim = focus->Center_Coord();
    // Keep both ends of a short-range engagement in frame. A target in
    // shroud or an unrecognized disguise must not steer the camera.
    for (const auto& enemy : contacts) {
        if (focus->TarCom != enemy.object) continue;
        const Coord pos = enemy.object->Center_Coord();
        aim.X += std::clamp((pos.X - aim.X) / 2, -1024, 1024);
        aim.Y += std::clamp((pos.Y - aim.Y) / 2, -1024, 1024);
        break;
    }
    return true;
}

void write_view(std::ostream& out)
{
    // All attack choices refer to this exact snapshot of visible contacts.
    // Only compute the pairs at decision time, never on intermediate frames.
    Entries own, contacts;
    collect(own, contacts);
    out << "{\"input_locked\":" << (Scen->IsInputLocked ? "true" : "false") << ",\"own\":[";
    objects(out, own, &contacts);
    out << "],\"contacts\":[";
    objects(out, contacts);
    // Only match the game's infiltration notifications to buildings that
    // the player can currently identify. Do not read the other house.
    out << "],\"infiltrated\":[";
    bool first = true;
    for (const auto& e : contacts) {
        if (e.object->Fetch_RTTI() != RTTI_BUILDING) continue;
        auto& events = RadarEventClass::RadarEvents;
        for (int i = 0; i < events.Count(); ++i) {
            const auto* event = events[i];
            if (event->Type != RADAREVENT_BUILDING_INFILTRATED || event->Location != e.object->Get_Cell()) continue;
            if (!first) out << ',';
            first = false;
            out << e.id;
            break;
        }
    }
    out << "],\"training\":{\"infantry\":" << (PlayerPtr->BarracksInfiltrated ? "true" : "false")
        << ",\"vehicles\":" << (PlayerPtr->WarFactoryInfiltrated ? "true" : "false")
        << ",\"allied\":" << (PlayerPtr->Side0TechInfiltrated ? "true" : "false")
        << ",\"soviet\":" << (PlayerPtr->Side1TechInfiltrated ? "true" : "false")
        << ",\"yuri\":" << (PlayerPtr->Side2TechInfiltrated ? "true" : "false")
        << "},\"money\":" << (PlayerPtr ? PlayerPtr->Available_Money() : 0)
        << ",\"power\":" << (PlayerPtr ? PlayerPtr->Power : 0)
        << ",\"drain\":" << (PlayerPtr ? PlayerPtr->Drain : 0) << '}';
}

void write_survey(std::ostream& out)
{
    if (!GameActive || ScenarioInit || !active() || player != PlayerPtr || Frame != last_frame) {
        out << "{\"ore\":[],\"runs\":[]}";
        return;
    }
    struct Run {
        int y, left, right;
        std::string_view type;
    };
    std::vector<Run> runs;
    out << "{\"ore\":[";
    bool comma = false;
    // Restrict each row to the map diamond (MapClass::In_Radar). Do not
    // disturb Map's global iterator or keep observations after sight is lost.
    const int w = Map.PlayRect.Width, h = Map.PlayRect.Height;
    for (int y = 1; y < w + h && y < MAP_CELL_H; ++y) {
        for (int x = 1 + std::abs(w - y); x < w + y && x <= w + 2 * h - y && x < MAP_CELL_W; ++x) {
            if (!on_map(x, y)) continue;
            const auto& cell = Map[Cell(x, y)];
            if (!visible_cell(cell)) continue;
            const int kind = ore_kind(cell);
            if (kind != TIBERIUM_NONE) {
                if (comma) out << ',';
                comma = true;
                out << '[' << x << ',' << y << ',' << int(cell.OverlayData) << ',' << kind << ']';
            }
            const auto type = surface(cell);
            if (!runs.empty() && runs.back().y == y && runs.back().right + 1 == x && runs.back().type == type)
                runs.back().right = x;
            else
                runs.push_back({y, x, x, type});
        }
    }
    out << "],\"runs\":[";
    comma = false;
    for (const auto& run : runs) {
        if (comma) out << ',';
        comma = true;
        out << '[' << run.y << ',' << run.left << ',' << run.right << ",\"" << run.type << "\"]";
    }
    out << "]}";
}

const char* command(const std::string& line)
{
    if (!GameActive || ScenarioInit || !active()) return "not_active";
    Line input{line};
    const auto cmd = input.word();
    const bool cell_order = cmd == "move" || cmd == "attack_move" || cmd == "harvest";
    const bool directed = cmd == "attack" || cmd == "capture" || cmd == "enter" ||
                          cmd == "infiltrate" || cmd == "disguise";
    if (!cell_order && cmd != "deploy" && cmd != "stop" && !directed) return "invalid_command";
    int id = 0, contact = 0, x = 0, y = 0;
    if (!input.number(id) || (cell_order && (!input.number(x) || !input.number(y))) ||
        (directed && !input.number(contact)) || !input.word().empty()) return "invalid_arguments";
    auto* unit = lookup(id, true);
    if (!controllable(unit)) return "invalid_unit";
    if (queue_full()) return "queue_full";
    if (cmd == "deploy" || cmd == "stop") {
        if (cmd == "deploy" && !can_deploy(unit)) return "cannot_deploy";
        const auto type = cmd == "deploy" ? EventClass::DEPLOY : EventClass::IDLE;
        return OutList.Add(EventClass(PlayerPtr->HeapID, type, TargetClass(unit))) ? nullptr : "queue_full";
    }

    TargetClass target, destination;
    MissionType mission;
    if (cell_order) {
        if (!on_map(x, y)) return "out_of_bounds";
        if (immobilized(unit)) return "immobilized";
    }
    if (cmd == "harvest") {
        if (!ore_vehicle(unit)) return "cannot_harvest";
        const Cell cell(x, y);
        const auto& ground = Map[cell];
        if (!visible_cell(ground)) return "not_visible";
        if (ore_kind(ground) == TIBERIUM_NONE || unit->What_Action(cell, false, true) != ACTION_HARVEST)
            return "cannot_harvest";
        // Match FootClass::Active_Click_With. Use the clicked ore cell as the
        // destination without a Move_Order adjustment to a different cell.
        mission = MISSION_HARVEST;
        destination = TargetClass(cell);
    } else if (cell_order) {
        // Move_Order finds a destination, but does not apply the infantry
        // and vehicle click restrictions during deployment.
        if (deployed(unit)) return "cannot_move";
        if (unit->Fetch_RTTI() == RTTI_UNIT) {
            const auto* vehicle = static_cast<const UnitClass*>(unit);
            if (vehicle->Deploying || vehicle->Undeploying) return "cannot_move";
        }
        if (cmd == "attack_move" && (!unit->Can_Player_Fire() || !unit->CanAttackOnTheMove()))
            return "cannot_attack_move";
        // Resolve terrain, bridges and MoveToShroud through the ordinary
        // ground-click code. The adjusted destination stays inside the game.
        const Cell clicked(x, y);
        const Cell cell = static_cast<FootClass*>(unit)->Move_Order(clicked, false);
        if (cell == CELL_NONE) {
            // A blind click may find no reachable nearby cell. Do not reveal
            // that pathfinder result in the acknowledgment. As in the UI,
            // the player has to observe whether the unit actually moves.
            if (unit->Techno_Type_Class()->IsMoveToShroud && !visible_cell(Map[clicked])) return nullptr;
            return "cannot_move";
        }
        mission = cmd == "move" ? MISSION_MOVE : MISSION_ATTACK_MOVE;
        destination = TargetClass(cell);
    } else if (cmd == "enter") {
        auto* vehicle = lookup(contact, true);
        if (!vehicle || !enter_cursor(unit, vehicle)) return "cannot_enter";
        mission = MISSION_ENTER;
        destination = TargetClass(vehicle);
    } else {
        auto* enemy = lookup(contact, false);
        if (!enemy) return "unknown_contact";
        if (cmd == "capture" || cmd == "infiltrate") {
            if (cmd == "capture" && !capture_cursor(unit, enemy)) return "cannot_capture";
            if (cmd == "infiltrate" && !infiltrate_cursor(unit, enemy)) return "cannot_infiltrate";
            mission = MISSION_CAPTURE;
            destination = TargetClass(enemy);
        } else {
            if (cmd == "disguise" && !disguise_cursor(unit, enemy)) return "cannot_disguise";
            if (!can_attack(unit) || !attack_cursor(unit, enemy)) return "cannot_attack";
            if (unit->What_Action(enemy, true) == ACTION_SABOTAGE) {
                if (immobilized(unit)) return "immobilized";
                mission = MISSION_SABOTAGE;
                destination = TargetClass(enemy);
            } else {
                mission = MISSION_ATTACK;
                target = TargetClass(enemy);
            }
        }
    }
    return Queue_Mission(TargetClass(unit), mission, target, destination) ? nullptr : "queue_full";
}
} // namespace ra2::bot
