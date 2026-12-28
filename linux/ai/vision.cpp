// SPDX-License-Identifier: GPL-3.0-or-later
#include "vision.h"
#include "orders.h"
#include <ostream>
#include <string>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "cell.h"
#include "detected.hh"
#include "house.h"
#include "isotype.h"
#include "scenario.h"
#include "techno.h"
#include "unit.h"
#include "unittype.h"

namespace ra2::ai {
namespace {
bool valid(int x, int y)
{
    // Cell narrows to short and Is_Valid indexes Map.Array without a bounds check.
    if (x < 0 || y < 0 || x >= MAP_CELL_W || y >= MAP_CELL_H) return false;
    const Cell p(x, y);
    return Map.In_Radar(p) && Map.Is_Valid(p);
}

char sight(const Coord& where)
{
    if (Map.Is_Shrouded(where)) return '0';
    return Scen->Special.IsFogOfWar && Map.Is_Fogged(where) ? '1' : '2';
}

bool live(const TechnoClass* object)
{
    if (!object || !object->House || !object->IsActive || object->IsInLimbo ||
        object->Strength <= 0) return false;
    const auto type = object->Fetch_RTTI();
    return type == RTTI_UNIT || type == RTTI_INFANTRY || type == RTTI_BUILDING;
}

bool detected(const TechnoClass* object)
{
    // As on the minimap, discovery alone doesn't give persistent tracking.
    DetectedType how = DETECTED_NONE;
    return !PlayerPtr->IsDefeated && object->IsDiscoveredByPlayer && sight(object->Center_Coord()) == '2' &&
           object->Is_Radar_Visible(how);
}

const char* kind(const TechnoClass* object)
{
    if (object->Fetch_RTTI() == RTTI_BUILDING) return "building";
    if (object->Fetch_RTTI() == RTTI_INFANTRY) return "infantry";
    const auto* type = static_cast<const UnitClass*>(object)->Class;
    if (type->DeploysInto) return "mcv";
    return type->Harvester ? "harvester" : "vehicle";
}

void position(std::ostream& out, const TechnoClass* object)
{
    const auto p = object->Center_Coord().As_Cell();
    out << ",\"x\":" << p.X << ",\"y\":" << p.Y;
}

void details(std::ostream& out, const TechnoClass* object)
{
    out << ",\"kind\":\"" << kind(object) << "\",\"hp\":" << object->Strength
        << ",\"mission\":" << int(object->Get_Mission());
}
} // namespace

bool Vision::on_map(int x, int y) const
{
    return valid(x, y) && Map.In_Local_Radar(Cell(x, y), false);
}

bool Vision::visible(int x, int y) const
{
    return on_map(x, y) && sight(Map[Cell(x, y)].Cell_Coord()) == '2';
}

void Vision::refresh()
{
    if (PlayerPtr->IsDefeated) {
        handles.clear();
        return;
    }
    if (cells.empty()) {
        // Do not disturb Map's iterator while the game loop is using it.
        cells.reserve(Map.PlayRect.Width * 2 * Map.PlayRect.Height);
        for (int v = 1; v <= 2 * Map.PlayRect.Height; ++v) {
            for (int u = 0; u < Map.PlayRect.Width; ++u) {
                const auto p = Map.PlayRect_To_Cell(Cell(u, v));
                if (valid(p.X, p.Y)) {
                    const auto& cell = Map[p];
                    // Ore is a changing overlay. A depleted patch must not
                    // remain marked as ore in the static ground channel.
                    const auto tile = cell.ITType;
                    const auto ground = tile != ISOTILE_NONE && tile < IsometricTileTypes.Count()
                        ? IsometricTileTypes[tile]->Land_Type(cell.SubTile) : LAND_CLEAR;
                    cells.push_back({p.X, p.Y, int(cell.Height), int(ground)});
                } else {
                    cells.push_back({-1, -1});
                }
            }
        }
    }
    for (auto& entry : handles) entry.second.present = false;
    for (int i = 0; i < Technos.Count(); ++i) {
        const auto* object = Technos[i];
        if (!live(object)) continue;
        const bool mine = object->House == PlayerPtr;
        if (!mine && !detected(object)) continue;
        auto& handle = handles[object->Fetch_ID()];
        if (!handle.uid || handle.mine != mine) handle = {next_uid++, mine, true};
        handle.present = true;
    }
    for (auto it = handles.begin(); it != handles.end();) {
        if (!it->second.present) it = handles.erase(it);
        else ++it;
    }
}

TechnoClass* Vision::lookup(int uid, bool mine) const
{
    // Resolve against live objects. Never retain pointers across engine frames.
    if (uid <= 0) return nullptr;
    for (int i = 0; i < Technos.Count(); ++i) {
        auto* object = Technos[i];
        if (!live(object) || (object->House == PlayerPtr) != mine) continue;
        const auto it = handles.find(object->Fetch_ID());
        if (it == handles.end() || it->second.uid != uid || it->second.mine != mine) continue;
        return mine || detected(object) ? object : nullptr;
    }
    return nullptr;
}

TechnoClass* Vision::own(int uid) const { return lookup(uid, true); }
TechnoClass* Vision::contact(int uid) const { return lookup(uid, false); }

void Vision::write_geometry(std::ostream& out) const
{
    out << "{\"width\":" << Map.PlayRect.Width << ",\"height\":" << 2 * Map.PlayRect.Height
        << ",\"cells\":[";
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i) out << ',';
        const auto& p = cells[i];
        if (p.x < 0) out << "null";
        else out << '[' << p.x << ',' << p.y << ']';
    }
    // Some outer cells belong to the map but are outside the command area.
    // This mask depends only on geometry, never elevation or path finding.
    out << "],\"playable\":\"";
    for (const auto& p : cells) out << (on_map(p.x, p.y) ? '1' : '0');
    out << "\"}";
}

void Vision::write(std::ostream& out) const
{
    out << "{\"frame\":" << Frame << ",\"credits\":" << PlayerPtr->Available_Money()
        << ",\"supply\":" << PlayerPtr->Power << ",\"drain\":" << PlayerPtr->Drain
        << ",\"defeated\":" << (PlayerPtr->IsDefeated ? "true" : "false");
    for (bool mine : {true, false}) {
        out << (mine ? ",\"own\":[" : ",\"contacts\":[");
        bool first = true;
        for (int i = 0; i < Technos.Count(); ++i) {
            const auto* object = Technos[i];
            if (!live(object) || (object->House == PlayerPtr) != mine) continue;
            const auto it = handles.find(object->Fetch_ID());
            if (it == handles.end() || it->second.mine != mine) continue;
            if (!first) out << ',';
            first = false;
            out << "{\"uid\":" << it->second.uid;
            position(out, object);
            if (mine) {
                details(out, object);
                // Units leaving a factory can be alive but still tethered.
                out << ",\"can_command\":" << (can_command(object) ? "true" : "false");
            }
            out << '}';
        }
        out << ']';
    }

    write_map(out, false, true);
    out << '}';
}

void Vision::write_map(std::ostream& out, bool labels, bool terrain) const
{
    // The ground trial has fixed terrain. Use the engine's exploration mask,
    // including cells briefly revealed between policy decisions. Current ore
    // values are available only while the cell is in sight.
    std::string mask(cells.size(), '.');
    out << ",\"ore\":[";
    bool first = true;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto& p = cells[i];
        if (p.x < 0) continue;
        const auto& cell = Map[Cell(p.x, p.y)];
        // The engine reveals all cells for post-game spectating. The final
        // observation of a defeated player must contain no spectator data.
        mask[i] = labels ? '2' : PlayerPtr->IsDefeated ? '0' : sight(cell.Cell_Coord());
        if (mask[i] != '2') continue;
        if (cell.Land != LAND_TIBERIUM || !cell.OverlayData) continue;
        if (!first) out << ',';
        first = false;
        out << '[' << i << ',' << int(cell.Tiberium_Type_Here()) << ',' << int(cell.OverlayData) << ']';
    }
    out << ']';
    if (!labels) out << ",\"sight\":\"" << mask << '"';
    if (!terrain) return;
    out << ",\"terrain\":[";
    first = true;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto& p = cells[i];
        if (mask[i] != '1' && mask[i] != '2') continue;
        if (!first) out << ',';
        first = false;
        out << '[' << i << ',' << p.height << ',' << p.land << ']';
    }
    out << ']';
}

void Vision::write_world(std::ostream& out, bool terrain, bool neutral) const
{
    // Privileged labels only. The caller controls access to this stream.
    out << "{\"frame\":" << Frame << ",\"seat\":" << (neutral ? -1 : int(PlayerPtr->HeapID)) << ",\"money\":[";
    for (int i = 0; i < Houses.Count(); ++i) {
        if (i) out << ',';
        out << Houses[i]->Available_Money();
    }
    out << "],\"objects\":[";
    bool first = true;
    for (int i = 0; i < Technos.Count(); ++i) {
        const auto* object = Technos[i];
        if (!live(object)) continue;
        if (!first) out << ',';
        first = false;
        out << "{\"owner\":" << int(object->House->HeapID) << ",\"id\":" << object->Fetch_ID()
            << ",\"class\":" << int(object->Fetch_RTTI())
            << ",\"type\":" << object->Techno_Type_Class()->Fetch_Heap_ID()
            << ",\"contact\":" << int(!neutral && object->House != PlayerPtr && detected(object));
        position(out, object);
        details(out, object);
        out << '}';
    }
    out << ']';
    write_map(out, true, terrain);
    out << '}';
}
} // namespace ra2::ai
