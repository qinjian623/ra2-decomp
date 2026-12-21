// SPDX-License-Identifier: GPL-3.0-or-later
#include "unit_art_catalog.h"
#include "art_roles.h"
#include "game_archive.h"
#include "../map/objects/art_names.h"
#include "../map/objects/trial_images.h"
#include "../map/voxel/vehicle.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <stdexcept>
#include <strings.h>

namespace ra2::game {
namespace {
using Kind = ArtKind;
struct Category { Kind kind; const char* list; const char* title; };
constexpr Category categories[] = {
    {Kind::building, "BuildingTypes", "Building"}, {Kind::infantry, "InfantryTypes", "Infantry"},
    {Kind::vehicle, "VehicleTypes", "Vehicle"}, {Kind::aircraft, "AircraftTypes", "Aircraft"},
    {Kind::model, nullptr, "Model"}
};

std::string folded(std::string value)
{
    for (char& c : value) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    return value;
}

using Key = std::pair<Kind,std::string>;

struct Candidates {
    std::map<Key,std::string> types;
    std::set<std::string> assigned;

    void add(Kind kind, const char* type)
    {
        if (!type || !objects::valid_stem(type)) return;
        if (types.size() >= 4096) throw std::runtime_error("too many local unit art candidates");
        types.emplace(Key{kind,folded(type)},type);
    }

    void collect(CCINIClass& rules, CCINIClass& art)
    {
        // Walk the parsed list once. Get_Entry by index restarts at the head.
        for (auto* section = rules.SectionList.First(); section && section->Is_Valid(); section = section->Next()) {
            for (const auto& group : categories) {
                if (!group.list || strcasecmp(group.list,section->Section)) continue;
                for (auto* e = section->EntryList.First(); e && e->Is_Valid(); e = e->Next()) {
                    auto name = objects::image_name(rules,e->Value);
                    if (name.empty()) continue;
                    add(group.kind,e->Value);
                    assigned.insert(folded(name));
                }
            }
        }
        // Mods can supply only ART. Keep the RULES type when its category
        // is known, and never infer a unit from an unlabelled .SHP file.
        for (auto* item = art.SectionList.First(); item && item->Is_Valid(); item = item->Next()) {
            auto* name = item->Section;
            if (!name || !objects::valid_stem(name) || assigned.count(folded(name))) continue;
            auto resolved = objects::image_name(rules,name);
            if (strcasecmp(name,resolved.c_str())) continue;
            if (art.Get_Bool(name,"Voxel",false)) add(Kind::model,name);
            else if (art.Is_Present(name,"Sequence")) add(Kind::infantry,name);
            else if (art.Is_Present(name,"Foundation") || art.Is_Present(name,"Buildup")) add(Kind::building,name);
        }
    }
};

void sprite_details(UnitArtChoice& row, const objects::SpriteProbe& p, bool infantry)
{
    row.file = p.image;
    row.details = "frames=" + std::to_string(p.frames) + " shadows=" + (p.shadow ? "yes" : "no");
    if (infantry) {
        for (auto role : art_roles) if (role.kind == Kind::infantry) row.roles.emplace_back(role.name);
        row.details += " actions=";
        std::string actions;
        auto action = [&](bool valid, const char* name) {
            if (valid) {
                if (!actions.empty()) actions += ',';
                actions += name;
            }
        };
        action(p.ready,"Ready");
        action(p.guard,"Guard");
        action(p.walk,"Walk");
        action(p.fire,"FireUp");
        row.details += actions;
        if (!p.ready || !p.guard || !p.walk || !p.fire) row.details += " (partial)";
    } else {
        row.details += " foundation=" + (p.foundation.empty() ? "unspecified" : p.foundation);
        for (auto role : art_roles)
            if (role.kind == Kind::building && (p.foundation.empty() || p.foundation == role.foundation))
                row.roles.emplace_back(role.name);
        if (!p.buildup.empty()) row.details += " buildup=" + p.buildup + " stages=" + std::to_string(p.stages);
    }
    if (!p.cameo.empty()) row.details += " cameo=" + p.cameo;
}

// Use RULES type names throughout. A model or sheet may be shared by
// unrelated types and the ART section is not necessarily a unit name.
const char* purpose(const CCINIClass& rules, Kind kind, const char* name)
{
    auto flag = [&](const char* key) { return rules.Get_Bool(name,key,false); };
    auto positive = [&](const char* key) { return rules.Get_Int(name,key,0) > 0; };
    if (kind == Kind::building) {
        char factory[80]{};
        rules.Get_String(name,"Factory","",factory,sizeof(factory));
        if (flag("ConstructionYard") || !strcasecmp(factory,"BuildingType")) return "Hub";
        if (!strcasecmp(factory,"InfantryType")) return "Post";
        if (!strcasecmp(factory,"UnitType")) return flag("Naval") ? "Dock" : "Works";
        if (flag("Helipad") || !strcasecmp(factory,"AircraftType")) return "Pad";
        if (flag("Refinery")) return "Plant";
        if (flag("IsBaseDefense")) return "Watch";
        if (positive("ProduceCashAmount")) return "Revenue";
        if (positive("InfantryGainSelfHeal")) return "Clinic";
        if (positive("UnitsGainSelfHeal")) return "Garage";
        if (positive("Power")) return "Power";
    } else if (kind == Kind::infantry && flag("Engineer")) {
        return "Fixer";
    } else if (kind == Kind::vehicle) {
        if (flag("Harvester")) return "Collector";
        if (flag("Naval") && positive("Passengers")) return "Ferry";
        char yard[80]{};
        if (rules.Get_String(name,"DeploysInto","",yard,sizeof(yard)) && objects::valid_stem(yard) &&
            rules.Get_Bool(yard,"ConstructionYard",false)) return "Constructor";
    }
    return nullptr;
}

void recommend(const CCINIClass& rules, std::vector<UnitArtChoice>& rows,
               const std::vector<std::pair<Kind,std::size_t>>& eligible)
{
    std::set<std::string> filled;
    auto offer = [&](UnitArtChoice& row, const char* role) {
        if (!role || !row.recommended.empty() ||
            std::find(row.roles.begin(),row.roles.end(),role) == row.roles.end() ||
            !filled.insert(role).second) return false;
        row.recommended = role;
        return true;
    };
    // Prefer the first usable entry in each original type list, even
    // when the gallery sorts its names in a different order.
    constexpr struct { const char *section, *key, *role; } lists[] = {
        {"AI","BuildConst","Hub"}, {"AI","BuildPower","Power"},
        {"AI","BuildRefinery","Plant"}, {"AI","BuildBarracks","Post"},
        {"AI","BuildWeapons","Works"}, {"AI","BuildDefense","Watch"},
        {"AI","BuildHelipad","Pad"}, {"AI","BuildNavalYard","Dock"},
        {"General","BaseUnit","Constructor"}, {"General","HarvesterUnit","Collector"},
        {"General","PadAircraft","Kite"}, {"General","Engineer","Fixer"}
    };
    for (const auto& list : lists) {
        char names[1024]{}, *next = nullptr;
        if (!rules.Get_String(list.section,list.key,"",names,sizeof(names))) continue;
        for (auto* name = strtok_r(names,", \t",&next); name; name = strtok_r(nullptr,", \t",&next)) {
            for (const auto& item : eligible) {
                auto& row = rows[item.second];
                if (!strcasecmp(name,row.type.c_str()) && offer(row,list.role)) break;
            }
            if (filled.count(list.role)) break;
        }
    }
    for (const auto& [kind,index] : eligible) {
        auto& row = rows[index];
        if (row.recommended.empty()) offer(row,purpose(rules,kind,row.type.c_str()));
    }
}
} // namespace

std::vector<UnitArtChoice> unit_art_choices()
{
    Packages packages;
    packages.mount_core();
    packages.mount_images();
    CCINIClass rules, art;
    objects::read_ini(rules,"RULESMD.INI","RULES.INI");
    objects::read_ini(art,"ARTMD.INI","ART.INI");
    Candidates candidates;
    candidates.collect(rules,art);
    // Several types can use the same artwork. Cache just the inspection
    // results. Each decoded sheet or model is released before the next one.
    std::map<Key,objects::SpriteProbe> sprites;
    std::map<Key,voxel::ModelProbe> models;
    std::vector<UnitArtChoice> rows;
    std::vector<std::pair<Kind,std::size_t>> eligible;
    for (const auto& [key,type] : candidates.types) {
        const auto kind = key.first;
        const auto section = objects::image_name(rules,type.c_str());
        if (section.empty()) continue;
        UnitArtChoice row{categories[int(kind)].title,type,section};
        bool complete = true;
        if (kind == Kind::building || kind == Kind::infantry) {
            const bool infantry = kind == Kind::infantry;
            auto [it,fresh] = sprites.try_emplace(Key{kind,folded(section)});
            if (fresh) it->second = objects::probe_sprite(art,section.c_str(),infantry);
            if (it->second.image.empty()) continue;
            const auto& p = it->second;
            // Unspecified foundations and partial actions remain selectable.
            complete = infantry ? p.ready && p.guard && p.walk && p.fire : !p.foundation.empty();
            sprite_details(row,p,infantry);
        } else {
            const auto stem = objects::image_name(art,section.c_str());
            if (stem.empty()) continue;
            const bool aircraft = kind == Kind::aircraft;
            auto [it,fresh] = models.try_emplace(Key{aircraft ? kind : Kind::vehicle,folded(stem)});
            if (fresh) it->second = voxel::probe_model(stem.c_str(),aircraft);
            const auto& model = it->second;
            if (!model.body) continue;
            row.file = stem + ".VXL";
            row.details = "motion=" + stem + ".HVA";
            if (!aircraft) {
                for (auto role : art_roles) if (role.kind == Kind::vehicle) row.roles.emplace_back(role.name);
                if (model.turret) row.details += " turret=" + stem + "TUR.VXL";
                if (model.barrel) row.details += " barrel=" + stem + "BARL.VXL";
            }
            if (aircraft || kind == Kind::model) row.roles.push_back("Kite");
            auto cameo = objects::probe_cameo(art,section.c_str());
            if (!cameo.empty()) row.details += " cameo=" + cameo;
        }
        if (row.roles.empty()) continue;
        if (complete) eligible.emplace_back(kind,rows.size());
        rows.push_back(std::move(row));
    }
    recommend(rules,rows,eligible);
    return rows;
}

int list_unit_art(bool profile_only)
try {
    const auto rows = unit_art_choices();
    if (profile_only) {
        bool any = false;
        for (const auto& row : rows) if (!row.recommended.empty()) {
            if (!any) std::puts("[UnitArt]");
            any = true;
            std::printf("%s=%s\n",row.recommended.c_str(),row.type.c_str());
        }
        if (!any) std::fputs("ra2: no recommended unit art. Use --list-unit-art for manual choices.\n",stderr);
        return any && !std::fflush(stdout) ? 0 : 1;
    }
    std::printf("Local unit art (%zu) - temperate, default shadows\n",rows.size());
    if (rows.empty()) {
        std::puts("No usable units in local RULES or ART. Use --list-content to browse individual files.");
        return 0;
    }
    std::puts("Choose a role and put its assignment under [UnitArt] in an art profile.");
    for (const auto& row : rows) {
        std::printf("%s %s  art=%s file=%s %s\n",row.kind.c_str(),row.type.c_str(),
                    row.section.c_str(),row.file.c_str(),row.details.c_str());
        std::printf("  %s=%s  roles:",row.roles.front().c_str(),row.type.c_str());
        for (const auto& role : row.roles) std::printf(" %s",role.c_str());
        std::putchar('\n');
        if (!row.recommended.empty()) std::printf("  recommended: %s=%s\n",row.recommended.c_str(),row.type.c_str());
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr,"ra2: cannot inspect unit art: %s\n",error.what());
    return 1;
}
} // namespace ra2::game
