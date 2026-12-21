// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_archive.h"
#include "catalog.h"
#include "../font/localization.h"
#include "interface_art.h"
#include <set>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "always.h"
#include "ccfile.h"
#include "ini.h"
#include "xstraw.h"
#include "_theater.h"
#include "audio_archives.h"
#include "mixfile.h"
#include "shp_frame.h"
#include "stringtable.h"

namespace {
void check_text(const ra2::game::Bytes& data)
{
    // Read the same bytes we just inspected, including any loose override.
    // The game ignores brackets in comments and sections with no entries.
    BufferStraw input(data.data(), static_cast<int>(data.size()));
    INIClass ini;
    if (!ini.Load(input, false) || !ini.Section_Count())
        throw std::runtime_error("missing INI section");
}

class DataCheck {
    ra2::game::Packages packages;
    int errors = 0;

    void open(const char* name)
    {
        try {
            const int count = packages.mount(name);
            std::printf("%s: %d entries\n", name, count);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s: %s\n", name, e.what());
            ++errors;
        }
    }

    void read(const char* name, bool csf)
    {
        try {
            auto data = ra2::game::read_resource(name,32*1024*1024);
            if (csf) {
                const unsigned labels = ra2::game::validate_csf(data);
                if (!StringTable::LoadFile("RA2MD.str")) throw std::runtime_error("StringTable load failed");
                std::printf("%s: %u labels loaded by StringTable\n", name, labels);
                StringTable::Unload();
            } else {
                // Check that the original file reader found text, not a stale
                // offset inside another MIX. No INI settings are applied.
                check_text(data);
                std::printf("%s: %d bytes read by CCFileClass\n", name, int(data.size()));
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s: %s\n", name, e.what());
            ++errors;
        }
    }

public:
    int run()
    {
        // Mirror WinMain and Init_Bootstrap_Mixfiles lookup order, without
        // applying settings, touching registry values or starting the game.
        for (auto name : {"LANGMD.MIX", "LANGUAGE.MIX"}) open(name);
        read("RA2MD.CSF", true);
        for (int i = 99; i >= 0; --i) {
            char name[20];
            std::snprintf(name, sizeof(name), "EXPANDMD%02d.MIX", i);
            if (RawFileClass(name).Is_Available()) open(name);
        }
        for (auto name : {"RA2MD.MIX", "RA2.MIX", "CACHEMD.MIX", "CACHE.MIX",
                          "LOCALMD.MIX", "LOCAL.MIX", "CONQMD.MIX", "GENERMD.MIX"}) open(name);
        for (auto name : {"RULESMD.INI", "ARTMD.INI", "AIMD.INI"}) read(name, false);
        std::printf("ra2: checked a subset of startup data, %d errors\n", errors);
        return errors ? 1 : 0;
    }
};
} // namespace

int check_game_data() { return DataCheck().run(); }

namespace ra2::game {
namespace {
// Package entries are addressed by name. A loose file takes priority when
// CCFileClass opens it, even if an index contains a file of the same name.
std::string package_origin(const char* name)
{
    std::string result, item = name;
    // Limit nesting even if a broken index points back to itself.
    for (int i = 0; i < 8 && !RawFileClass(item.c_str()).Is_Available(); ++i) {
        MixFileClass* parent = nullptr;
        if (!MixFileClass::Offset(item.c_str(), nullptr, &parent) || !parent || !parent->Filename) break;
        item = parent->Filename;
        if (result.empty()) result = item;
        else result = item + ":" + result;
    }
    return result;
}

enum class Type { text, archive, shape, palette, audio };
const char* inspect(const char* name, Type type)
{
    if (!CCFileClass(name).Is_Available(0)) return "Not found";
    try {
        if (type == Type::archive || type == Type::audio) {
            // Keep these temporary indexes out of the menu's lookup order.
            Packages probe;
            probe.mount(name);
            if (type == Type::audio && !(probe.contains("AUDIO.IDX") && probe.contains("AUDIO.BAG")))
                return "Incomplete sound pair";
        } else if (type == Type::palette) {
            palette_colors(read_resource(name,768));
        } else if (type == Type::shape) {
            read_shp_frame(read_resource(name,32*1024*1024),0);
        } else {
            const auto bytes = read_resource(name,32*1024*1024);
            if (!std::strcmp(std::strrchr(name,'.'),".CSF")) validate_csf(bytes);
            else check_text(bytes);
        }
        return "Readable";
    } catch (const std::exception&) {
        return "Read error";
    }
}

struct Inventory {
    Entries rows;
    bool report;

    void append(const char* group, const std::string& path, const char* status, std::string origin = {})
    {
        if (report) {
            std::printf("%s\t%s\t%s\t%s\n",path.c_str(),i18n::translate(status),
                        i18n::translate(group),!origin.empty() ? origin.c_str() :
                        !std::strcmp(status,"Not found") ? "-" : ".");
        } else {
            std::string label = i18n::translate(group);
            label += "    /    ";
            label += i18n::translate(status);
            label += "    /    " + path;
            if (!origin.empty()) label += "  (" + origin + ")";
            rows.push_back({path,std::move(label)});
        }
    }

    void one(const char* group, const std::string& path, Type type = Type::archive)
    {
        const char* name = path.c_str();
        const auto status = inspect(name,type);
        append(group,path,status,std::strcmp(status,"Not found") ? package_origin(name) : "");
    }

    void series(const char* group, const char* prefix)
    {
        bool found = false;
        for (const auto dir : {"","MIXFILES/"}) for (int i = 0; i <= 3; ++i) {
            const std::string name = std::string(dir) + prefix + "0" + std::to_string(i) + ".MIX";
            if (CCFileClass(name.c_str()).Is_Available(0)) {
                one(group,name);
                found = true;
            }
        }
        if (!found) append(group,std::string(prefix)+"0[0-3].MIX","Not found");
    }

    void read()
    {
        for (const auto* name : {"RA2MD.MIX", "LANGMD.MIX", "RA2MD.CSF", "RULESMD.INI", "ARTMD.INI",
                                "AIMD.INI", "BATTLEMD.INI", "MPMODESMD.INI", "EVAMD.INI", "SOUNDMD.INI", "THEMEMD.INI"})
            one("Expansion",name,std::strstr(name,".MIX") ? Type::archive : Type::text);
        for (const auto* name : {"RA2.MIX", "LANGUAGE.MIX", "RA2.CSF", "RULES.INI", "ART.INI",
                                "AI.INI", "BATTLE.INI", "MPMODES.INI", "EVA.INI", "SOUND.INI", "THEME.INI"})
            one("Base game",name,std::strstr(name,".MIX") ? Type::archive : Type::text);
        for (int i = 99; i >= 0; --i) {
            char name[24];
            std::snprintf(name,sizeof(name),"EXPANDMD%02d.MIX",i);
            if (RawFileClass(name).Is_Available()) one("Expansion",name);
        }
        for (const auto* name : {"CACHEMD.MIX","CACHE.MIX","LOCALMD.MIX","LOCAL.MIX","NTRLMD.MIX","NEUTRAL.MIX"})
            one("Game archives",name);
        for (const auto& image : interface_images) one("Interface images",image.name,Type::shape);
        for (const auto* name : {"SHELL.PAL","SHELL2.PAL","MAINBTTN.PAL","SDBTNANM.PAL",
                                 "CAMEO.PAL","TEMPERAT.PAL","GLSMD.PAL"})
            one("Palettes",name,Type::palette);
        for (const auto* name : {"CONQMD.MIX","CONQUER.MIX","GENERMD.MIX","GENERIC.MIX",
                                 "CAMEOMD.MIX","CAMEO.MIX"}) one("Unit graphics",name);
        for (const auto* name : {"ISOGENMD.MIX","ISOGEN.MIX"}) one("Terrain",name);
        std::set<std::string> seen;
        for (const auto& info : Theaters)
            for (const auto& file : tiles::theater_archives(info.Name))
                if (seen.insert(file).second) one("Terrain",file);
        for (auto name : {"MULTIMD.MIX","MULTI.MIX"}) one("Map packs",name);
        for (auto prefix : {"MAPSMD","MAPS"}) series("Map packs",prefix);
        for (auto prefix : {"MOVMD","MOVIES"}) series("Movies",prefix);
        for (auto name : {"THEMEMD.MIX","THEME.MIX"}) {
            const auto disc = std::string("MIXFILES/") + name;
            if (!CCFileClass(name).Is_Available(0) && CCFileClass(disc.c_str()).Is_Available(0))
                one("Music",disc);
            else one("Music",name);
        }
        const bool idx = RawFileClass("AUDIO.IDX").Is_Available();
        const bool bag = RawFileClass("AUDIO.BAG").Is_Available();
        if (idx || bag) append("Audio","AUDIO.IDX + AUDIO.BAG",idx && bag ? "Pair found" : "Incomplete sound pair");
        for (auto name : audio::sound_archives)
            if (!std::strchr(name,'/') || CCFileClass(name).Is_Available(0))
                one("Audio",name,Type::audio);
    }
};
} // namespace

Entries game_files()
{
    Inventory list{{},false};
    list.read();
    return std::move(list.rows);
}

int list_resources()
{
    Packages packages;
    packages.mount_core();
    Inventory list{{},true};
    list.read();
    return 0;
}
} // namespace ra2::game
