// SPDX-License-Identifier: GPL-3.0-or-later
#include "art_profile.h"
#include "art_roles.h"
#include "../map/objects/art_names.h"
#include "xstraw.h"
#include <filesystem>
#include <fstream>
#include <strings.h>

namespace ra2::game {
namespace {
using Kind = ArtKind;

const char* main_section(Kind kind)
{
    switch (kind) {
        case Kind::building: return "BuildingImages";
        case Kind::infantry: return "InfantryImages";
        case Kind::vehicle: return "VehicleModels";
        case Kind::aircraft: return "AircraftModels";
        case Kind::model: break;
    }
    return nullptr;
}
}

std::string art_choice(const CCINIClass& choices, const ArtRole& role)
{
    char value[80]{};
    for (auto* section : {main_section(role.kind),"UnitArt","Cameos","BuildingBuildups"})
        if (section && choices.Get_String(section,role.name,"",value,sizeof(value)) && objects::valid_stem(value))
            return value;
    return {};
}

bool set_art_choice(CCINIClass& choices, const ArtRole& role, const std::string& type)
{
    if (!type.empty() && (!objects::valid_stem(type.c_str()) || type.find('\0') != type.npos)) return false;
    // An explicit image, icon or mask override takes precedence over
    // UnitArt. Clear just this role when the player picks a replacement.
    for (auto* section : {main_section(role.kind),"UnitArt","Cameos","BuildingBuildups",
                         "BuildingShadows","InfantryShadows"})
        if (section && choices.Is_Present(section,role.name)) choices.Clear(section,role.name);
    return type.empty() || choices.Put_String("UnitArt",role.name,type.c_str());
}

bool import_art_profile(CCINIClass& choices, const std::string& file)
{
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path path(file);
    if (strcasecmp(path.extension().c_str(), ".ini") || !fs::is_regular_file(path, error)) return false;
    const auto size = fs::file_size(path, error);
    if (error || !size || size > 65536) return false;
    std::string data(size, '\0');
    std::ifstream stream(path, std::ios::binary);
    if (!stream.read(data.data(), size) || stream.peek() != EOF || data.find('\0') != data.npos) return false;
    BufferStraw input(data.data(), int(data.size()));
    CCINIClass source;
    if (!source.Load(input, false)) return false;

    // Copy only known display options, not paths, comments or unrelated INI
    // sections. Reject the entire selection if a known value is invalid.
    bool selected = false;
    for (auto role : art_roles) {
        auto take = [&](const char* section, bool flag = false) {
            if (!source.Is_Present(section,role.name)) return true;
            char value[80]{};
            source.Get_String(section,role.name,"",value,sizeof(value));
            if (flag) {
                if (!strcasecmp(value,"yes") || !strcasecmp(value,"true") || !std::strcmp(value,"1"))
                    return choices.Put_Bool(section,role.name,true);
                if (!strcasecmp(value,"no") || !strcasecmp(value,"false") || !std::strcmp(value,"0"))
                    return choices.Put_Bool(section,role.name,false);
                return false;
            }
            if (!objects::valid_stem(value)) return false;
            selected = true;
            return choices.Put_String(section,role.name,value);
        };
        if (!take("UnitArt") || !take(main_section(role.kind)) || (role.icon && !take("Cameos"))) return false;
        if (role.kind == Kind::building && (!take("BuildingBuildups") || !take("BuildingShadows",true))) return false;
        if (role.kind == Kind::infantry && !take("InfantryShadows",true)) return false;
    }
    return selected;
}

void resolve_unit_art(CCINIClass& choices, CCINIClass& art)
{
    const bool aliases = choices.Is_Present("UnitArt");
    if (aliases || choices.Is_Present("BuildingImages") || choices.Is_Present("BuildingBuildups") ||
        choices.Is_Present("InfantryImages"))
        objects::read_ini(art,"ARTMD.INI","ART.INI");
    if (!aliases) return;

    CCINIClass rules;
    objects::read_ini(rules,"RULESMD.INI","RULES.INI");
    for (auto role : art_roles) {
        char type[80]{}, stem[80]{};
        if (!choices.Get_String("UnitArt",role.name,"",type,sizeof(type)) || !objects::valid_stem(type)) continue;
        // The rules select an ART section. That section may use a different
        // file stem. Do not follow further aliases or alter the unit itself.
        const auto resolved = objects::image_name(rules,type);
        if (resolved.empty()) continue;
        const auto* section = resolved.c_str();
        const auto* group = main_section(role.kind);
        if (!choices.Is_Present(group,role.name)) {
            if (role.kind == Kind::vehicle || role.kind == Kind::aircraft) {
                const auto model = objects::image_name(art,section);
                if (!model.empty()) choices.Put_String(group,role.name,model.c_str());
            } else {
                // Keep the section for foundation, buildup, theater and
                // animation sequence lookups in the existing sprite loader.
                choices.Put_String(group,role.name,section);
            }
        }
        if (role.icon && !choices.Is_Present("Cameos",role.name) &&
            art.Get_String(section,"Cameo","",stem,sizeof(stem)) && objects::valid_stem(stem))
            choices.Put_String("Cameos",role.name,stem);
    }
}
} // namespace ra2::game
