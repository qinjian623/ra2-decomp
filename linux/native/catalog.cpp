// SPDX-License-Identifier: GPL-3.0-or-later
#include "catalog.h"
#include "image_view.h"
#include "interface_art.h"
#include "map_generator.h"
#include "game_archive.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string_view>
#include "always.h"
#include "_theater.h"
#include "campaign.h"
#include "ccini.h"
#include "csf.h"
#include "globals.h"
#include "mixfile.h"
#include "_mixfile.h"
#include "movie.h"
#include "multiplayer.h"
#include "ra2_wide.h"
#include "rules.h"
#include "session.h"
#include "scenario.h"
#include "stringtable.h"
#include "mission_text.h"
#include "map_title.h"

void Init_Campaigns();
void Init_Game_Modes();
void Free_Game_Modes();
DynamicVectorClass<MultiplayerGameMode*>& Game_Modes();
int Is_String_Table_Loaded();
void __fastcall Read_Map_Header(const char*, wchar_t*, char*, char*, bool*, int*, int*);

namespace ra2::game {
namespace {
std::string title(const wchar_t* wide, bool multiline = false)
{
    if (!wide || !*wide || !wcsncmp(wide,L"***FATAL",8) || !wcsncmp(wide,L"MISSING:",8) ||
        !wcscmp(wide,L"No Name")) return {};
    const int bytes = ra2_wide_to_mb(wide, -1, nullptr, 0);
    if (bytes <= 1 || bytes > 32768) return {};
    std::string out(bytes, 0);
    if (ra2_wide_to_mb(wide, -1, out.data(), bytes) != bytes) return {};
    out.pop_back();
    for (auto& c : out) {
        if (multiline && (c == '\r' || c == '\n')) continue;
        if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
    }
    return out;
}

Entry* add(Entries& entries, const std::string& path, const std::string& label = {})
{
    if (path.empty() || path.size() >= _MAX_PATH || path.find_first_of("\n\r\t") != path.npos) return nullptr;
    for (auto& entry : entries)
        if (!strcasecmp(entry.path.c_str(),path.c_str())) return &entry;
    entries.push_back({path,label.empty() ? path : label});
    return &entries.back();
}

void read_campaigns()
{
    if (CCFileClass("BATTLEMD.INI").Is_Available(0) || CCFileClass("BATTLE.INI").Is_Available(0)) {
        Init_Campaigns();
        return;
    }

    // Init_Campaigns always opens a main index after reading standalone
    // expansions. With neither index installed, only do its wildcard pass.
    WIN32_FIND_DATAA item{};
    const auto handle = FindFirstFileA("BATTLEMD*.INI", &item);
    if (handle == INVALID_HANDLE_VALUE) return;
    struct Search {
        HANDLE handle;
        ~Search() { FindClose(handle); }
    } search{handle};
    constexpr DWORD skip = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM |
                           FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_TEMPORARY;
    do {
        if (item.dwFileAttributes & skip) continue;
        CCFileClass file(item.cFileName);
        CCINIClass ini;
        if (file.Is_Available(0) && ini.Load(file, false, false)) Read_Battle_INI(ini);
    } while (FindNextFileA(handle, &item));
}

// A battle only names the first map. ScenarioClass also looks up each
// chapter by its filename in the mission index, including maps inside MIX.
void add_missions(Entries& entries)
{
    CCFileClass file;
    CCINIClass ini;
    if (!missions::index(file) || file.Size() > 4 * 1024 * 1024 || !ini.Load(file, false, false)) return;
    for (auto* section = ini.SectionList.First(); section && section->Is_Valid(); section = section->Next()) {
        const char* path = section->Section;
        if (!path || !*path || std::strlen(path) >= _MAX_PATH || std::strpbrk(path, ":/\\\t\n\r")) continue;
        const auto* ext = std::strrchr(path, '.');
        if (!ext || path == ext || strcasecmp(ext, ".map") || !CCFileClass(path).Is_Available(0)) continue;
        char key[sizeof(CSFLabel::Name)]{};
        const bool strings = Is_String_Table_Loaded();
        auto name = strings ? title(missions::label(ini, path, "UIName", key)) : std::string();
        wchar_t wide[1024]{};
        if (name.empty() && missions::read_name(ini, path, wide)) name = title(wide);
        auto* entry = add(entries, path, "Mission / " + (name.empty() ? path : name));
        if (!entry) continue;
        if (!name.empty() && entry->label.rfind("Campaign / ", 0) == 0 && entry->label != "Campaign / " + name) {
            if (entry->label.find("for debug/testing") != std::string::npos)
                entry->label = "Campaign / " + name;
            else entry->label += " / " + name;
        }
        if (strings) entry->briefing = title(missions::briefing(ini, path, key), true);
    }
}

void add_field(Entries& entries, const std::filesystem::path& path)
{
    const auto ext = path.extension();
    if (!strcasecmp(ext.c_str(), ".zip")) {
        // Only the user's maps directory opts into ZIP discovery. Inspect
        // its top level once; the file picker expands a selected YRO/MMX.
        for (const auto& name : map_members(path.string()))
            add(entries, path.string() + ':' + name, path.filename().string() + " / " + name);
        return;
    }
    if (!strcasecmp(ext.c_str(), ".mmx") || !strcasecmp(ext.c_str(), ".yro")) {
        auto names = map_members(path.string());
        if (names.size() > 1) {
            for (const auto& name : names)
                add(entries, path.string() + ':' + name, path.filename().string() + " / " + name);
            return;
        }
    }
    add(entries, path.string(), path.filename().string());
}

void add_classic_map(Entries& entries, const std::filesystem::path& path)
{
    // SessionClass reads [Basic] names for loose YRM files only.
    wchar_t description[64]{};
    char digest[32]{}, modes[256]{};
    bool official = false;
    int min_players = 2, max_players = 4;
    Read_Map_Header(path.c_str(), description, digest, modes, &official, &min_players, &max_players);
    add(entries, path.string(), title(description));
}

// Same title and player suffix as SessionClass, but the description must
// come from this packet even when another YRO contains the same map.
std::string yro_title(const CCINIClass& ini, const char* section, const std::string& fallback)
{
    wchar_t wide[DESCRIP_MAX]{};
    if (ini.Is_Present(section, "DescriptionText")) {
        map_text::read<DESCRIP_MAX>(ini, section, "DescriptionText", "", wide);
    } else if (Is_String_Table_Loaded()) {
        ini.ReadStringtableEntry(section, "Description", wide, DESCRIP_MAX);
    }
    if (!*wide && !ini.Is_Present(section, "MinPlayers") &&
        !ini.Is_Present(section, "MaxPlayers")) return fallback;
    const int low = ini.Get_Int(section, "MinPlayers", 2);
    const int high = ini.Get_Int(section, "MaxPlayers", 4);
    std::string players = "(" + std::to_string(low);
    if (low != high) players += "-" + std::to_string(high);
    players += ")";
    const auto keep = std::max(0, DESCRIP_MAX - int(players.size()) - 2);
    map_text::finish(wide, keep);
    const auto name = title(wide);
    return (name.empty() ? fallback : name) + " " + players;
}

void add_yro(Entries& entries, const std::filesystem::path& path)
{
    const auto prefix = path.string() + ':';
    map_members(path.string(), [&](const auto& name, const CCINIClass& ini, const char* section) {
        const auto fallback = path.filename().string() + " / " + name;
        add(entries, prefix + name, yro_title(ini, section, fallback));
    });
}

void scan(Entries& entries, std::initializer_list<const char*> suffixes)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    for (fs::directory_iterator it(".",ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code status;
        if (!fs::is_regular_file(it->symlink_status(status))) continue;
        auto path = it->path().filename();
        for (auto ext : suffixes) {
            if (strcasecmp(path.extension().c_str(),ext)) continue;
            if (!strcasecmp(ext, ".mmx")) add_field(entries, path);
            else if (!strcasecmp(ext, ".yro")) add_yro(entries, path);
            else if (!strcasecmp(ext, ".mpr")) add_classic_map(entries, path);
            else add(entries,path.string());
            break;
        }
    }
    std::sort(entries.begin(),entries.end(),[](const Entry& a, const Entry& b) { return a.path < b.path; });
}

struct Scenarios {
    SessionClass session;
    int previous = ExpandYROMix.Count();
    ~Scenarios()
    {
        session.Free_Scenario_Descriptions();
        while (ExpandYROMix.Count() > previous) {
            delete ExpandYROMix[ExpandYROMix.Count()-1];
            ExpandYROMix.Delete_Index(ExpandYROMix.Count()-1);
        }
        while (Campaigns.Count()) delete Campaigns[0];
    }
};

struct Strings {
    bool owned = !Is_String_Table_Loaded() && StringTable::LoadFile(
        CCFileClass("RA2MD.CSF").Is_Available(0) ? "RA2MD.str" : "RA2.str");
    ~Strings() { if (owned) StringTable::Unload(); }
};
} // namespace

Entries installed_campaigns(Packages& packages)
{
    if (GameActive || Campaigns.Count()) throw std::logic_error("campaigns already in use");
    // The installed game needs the expansion. Do not offer standalone maps,
    // training campaigns or a classic-only installation on this page.
    if (!packages.optional("RA2MD.MIX")) return {};
    auto readable = [](const char* name) {
        CCFileClass file(name);
        return file.Is_Available(0) && file.Open() && file.Size() > 0;
    };
    for (const char* file : {"BATTLEMD.INI","RULESMD.INI","ARTMD.INI","RA2MD.CSF"})
        if (!readable(file)) return {};
    Strings strings;
    if (!Is_String_Table_Loaded()) return {};
    packages.mount_maps();
    Scenarios catalog;
    read_campaigns();
    Entries entries, missions;
    if (Campaigns.Count()) add_missions(missions);
    for (int i = 0; i < Campaigns.Count(); ++i) {
        const auto* campaign = Campaigns[i];
        const std::string id = campaign->Name();
        if (id.empty() || id.size() > 31 ||
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != id.npos)
            continue;
        const auto* map = campaign->ScenarioName;
        if (!*map || std::strpbrk(map,":/\\\t\r\n") || !readable(map)) continue;
        // Two campaigns may use the same map. Keep the ID distinct even if
        // their translated titles are also identical.
        const auto mission = std::find_if(missions.begin(),missions.end(),[&](const auto& item) {
            return !strcasecmp(item.path.c_str(),map);
        });
        auto label = title(campaign->Description);
        // Some entries in the battle index are development notes. The
        // mission index has the operation title shown on the loading screen.
        constexpr std::string_view prefix = "Mission / ";
        if (mission != missions.end() && mission->label.rfind(prefix,0) == 0 &&
            mission->label.size() > prefix.size() && strcasecmp(mission->label.c_str()+prefix.size(),map))
            label = mission->label.substr(prefix.size());
        if (label.empty()) label = map;
        auto* entry = add(entries,id,id + "    " + label);
        if (entry && mission != missions.end()) entry->briefing = mission->briefing;
    }
    return entries;
}

Entries maps(Packages& packages)
{
    if (GameActive || Campaigns.Count()) throw std::logic_error("campaigns already in use");
    packages.mount_maps();
    Strings strings;
    Scenarios catalog;
    Entries entries;
    read_campaigns();
    for (int i=0; i<Campaigns.Count(); ++i) {
        auto* campaign = Campaigns[i];
        if (!CCFileClass(campaign->ScenarioName).Is_Available(0)) continue;
        auto name = title(campaign->Description);
        add(entries,campaign->ScenarioName,
            "Campaign / " + (name.empty() ? campaign->ScenarioName : name));
    }
    add_missions(entries);
    catalog.session.Read_Scenario_Descriptions();
    auto& missions = catalog.session.Scenarios;
    for (int i=0; i<missions.Count(); ++i) {
        const auto* item = missions[i];
        const auto* file = item->Get_Filename();
        if (!file || !*file || std::strpbrk(file,":/\\")) continue;
        // The global MIX index only identifies the first package with
        // this filename. scan() reads YRO descriptions and members together.
        MFCD* owner = nullptr;
        if (MFCD::Offset(file,nullptr,&owner) && owner &&
            !strcasecmp(std::filesystem::path(owner->Filename).extension().c_str(),".yro")) continue;
        if (CCFileClass(file).Is_Available(0)) add(entries,file,title(item->Description()));
    }
    scan(entries,{".mmx",".yro",".yrm",".mpr",".map"});
    // The chooser shows the label alone. Two packets can give their
    // different maps the exact same title and player count.
    std::map<std::string, int> counts;
    for (const auto& entry : entries) ++counts[entry.label];
    for (auto& entry : entries) {
        const auto separator = entry.path.find(':');
        if (separator != entry.path.npos && counts.at(entry.label) > 1)
            entry.label += " [" + entry.path.substr(0,separator) + " / " + entry.path.substr(separator+1) + "]";
    }
    // Include fields generated from the Linux menu in both the map list
    // and network setup, independent of the original game directory.
    namespace fs = std::filesystem;
    const auto folder = generated_map_directory();
    if (!folder.empty()) {
        std::error_code error;
        const auto first = entries.size();
        for (fs::directory_iterator it(folder, error), end; it != end && !error; it.increment(error)) {
            const auto& path = it->path();
            std::error_code status;
            const auto extension = path.extension().string();
            if ((!strcasecmp(extension.c_str(), ".map") || !strcasecmp(extension.c_str(), ".yrm") ||
                 !strcasecmp(extension.c_str(), ".mpr") || !strcasecmp(extension.c_str(), ".mmx") ||
                 !strcasecmp(extension.c_str(), ".yro") || !strcasecmp(extension.c_str(), ".zip")) &&
                fs::is_regular_file(it->symlink_status(status)))
                add_field(entries, path);
        }
        std::sort(entries.begin() + first, entries.end(), [](const Entry& a, const Entry& b) {
            return a.label < b.label;
        });
    }
    return entries;
}

Entries modes()
{
    Entries entries;
    if (GameActive || Scen || Game_Modes().Count()) throw std::logic_error("game modes are already in use");
    if (!CCFileClass("MPMODESMD.INI").Is_Available(0) && !CCFileClass("MPMODES.INI").Is_Available(0))
        return entries;
    Strings strings;
    // Cooperative campaigns draw a random map during mode construction.
    // Keep the temporary scenario alive through mode destruction as well.
    ScenarioClass scenario;
    struct Cleanup { ~Cleanup() { Free_Game_Modes(); Scen = nullptr; } } cleanup;
    Scen = &scenario;
    Init_Game_Modes();
    for (int i = 0; i < Game_Modes().Count(); ++i) {
        const auto& mode = *Game_Modes()[i];
        auto name = title(mode.UIName.get());
        if (name.empty()) name = mode.MapFilter.get();
        name += mode.RandomMapsAllowed ? " / AI allowed" : " / Human players";
        entries.push_back({mode.INIFilename.get(), name});
    }
    return entries;
}

Entries movies(Packages& packages)
{
    packages.mount_movies();
    Entries entries;
    CCFileClass file("ARTMD.INI");
    if (!file.Is_Available(0)) file.Set_Name("ART.INI");
    CCINIClass ini;
    if (file.Is_Available(0) && file.Size() < 32*1024*1024 && ini.Load(file,false,false)) {
        // Only show movie files actually present. Listing a file must not
        // change the game profile's list of unlocked campaign movies.
        const int count = ini.Entry_Count("Movies");
        for (int i=0; i<count; ++i) {
            char base[128]{};
            if (!ini.Get_String("Movies",ini.Get_Entry("Movies",i),"",base,sizeof(base)) ||
                std::strpbrk(base,":/\\")) continue;
            std::filesystem::path p(base);
            // Honour an explicit extension. Older movie lists often supply
            // just a base name; prefer Bink if both formats are available.
            if (!p.has_extension()) {
                p.replace_extension(".BIK");
                if (!CCFileClass(p.c_str()).Is_Available(0)) p.replace_extension(".VQA");
            } else if (!strcasecmp(p.extension().c_str(), ".VQA")) {
                p.replace_extension(".VQA");
            } else if (!strcasecmp(p.extension().c_str(), ".BIK")) {
                p.replace_extension(".BIK");
            } else continue;
            if (CCFileClass(p.c_str()).Is_Available(0)) add(entries,p.string());
        }
    }
    scan(entries,{".bik", ".vqa"});
    return entries;
}

Entries models()
{
    // MIX entries have numeric identifiers. Get candidate voxel names
    // from the same unit lists and art sections as the terrain viewer.
    auto load = [](CCINIClass& ini, const char* expansion, const char* classic) {
        CCFileClass file(expansion);
        if (!file.Is_Available(0)) file.Set_Name(classic);
        return file.Is_Available(0) && file.Size() < 32*1024*1024 && ini.Load(file,false,false);
    };
    Entries entries;
    CCINIClass rules, art;
    if (load(rules, "RULESMD.INI", "RULES.INI") && load(art, "ARTMD.INI", "ART.INI")) {
        for (const char* section : {"VehicleTypes", "AircraftTypes"}) {
            const int count = rules.Entry_Count(section);
            for (int i = 0; i < count; ++i) {
                char type[128]{}, image[128]{}, stem[128]{};
                if (!rules.Get_String(section,rules.Get_Entry(section,i),"",type,sizeof(type)) ||
                    !rules.Get_String(type,"Image",type,image,sizeof(image)) || std::strpbrk(image,":/\\") ||
                    !art.Get_Bool(image,"Voxel",false) || !art.Get_String(image,"Image",image,stem,sizeof(stem)) ||
                    std::strpbrk(stem,":/\\")) continue;
                auto include = [&](const char* suffix) {
                    auto file = std::string(stem) + suffix + ".VXL";
                    if (CCFileClass(file.c_str()).Is_Available(0)) add(entries,file);
                };
                include("");
                if (rules.Get_Bool(type,"Turret",false)) {
                    include("TUR");
                    include("BARL");
                }
            }
        }
    }
    scan(entries,{".vxl"});
    return entries;
}

namespace {
std::string upper_name(std::string name)
{
    for (char& c : name)
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    return name;
}

bool image_key(std::string_view key)
{
    if (key == "IMAGE" || key == "CAMEO" || key == "ALTCAMEO" || key == "BUILDUP" ||
        key == "ALPHAIMAGE") return true;
    // ActiveAnimTwoDamaged is a sheet. ActiveAnimTwoPowered and the
    // positioning and timing keys beside it are not filenames.
    for (std::string_view suffix : {"DAMAGED","GARRISONED","TWO","THREE","FOUR"})
        if (key.size() > suffix.size() && key.substr(key.size()-suffix.size()) == suffix)
            key.remove_suffix(suffix.size());
    return key == "LOWPOWER" || key == "SUPERLOWPOWER" ||
           (key.size() >= 4 && key.substr(key.size()-4) == "ANIM");
}

// Some animation lists deliberately reference a 0x0 SHP (e.g. NULL.SHP).
// It has only a frame directory and nothing to display. Avoid opening every
// sprite in the archive just to identify this kind of placeholder.
bool empty_sheet(const std::string& name, std::uintmax_t size)
{
    if (size < 32 || (size-8)%24 || size > 8+24*65535) return false;
    CCFileClass file(name.c_str());
    unsigned char header[8]{};
    return file.Read(header,sizeof(header)) == sizeof(header) &&
        !header[0] && !header[1] && !header[2] && !header[3] && !header[4] && !header[5] &&
        size == 8u + 24u*(header[6] + 256*header[7]);
}

struct ImageIndex {
    // A loose file wins over the same MIX member. Preserve its spelling for
    // case-sensitive filesystems, while sorting and matching as the engine does.
    std::map<std::string,std::string> files;
    std::set<std::string> stems;
    std::string trial;

    void local()
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        for (fs::directory_iterator it(".",ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = it->path().filename().string();
            if (name.empty() || name.size() >= _MAX_PATH || name.front() == '.' ||
                name.find_first_of(":/\\") != name.npos ||
                std::any_of(name.begin(),name.end(),[](unsigned char c) { return c < 32 || c == 127; })) continue;
            const auto key = upper_name(name);
            const auto ext = fs::path(key).extension();
            if (key != "TRIALART.INI" && ext != ".SHP" && ext != ".PCX" &&
                !is_theater_image(it->path().c_str())) continue;
            std::error_code status;
            if (!fs::is_regular_file(it->symlink_status(status)) || !it->file_size(status) || status ||
                !std::ifstream(it->path(),std::ios::binary)) continue;
            if (ext == ".SHP" && empty_sheet(name,it->file_size(status))) continue;
            auto& actual = key == "TRIALART.INI" ? trial : files[key];
            if (actual.empty() || name < actual) actual = name;
        }
    }

    void member(const std::string& file, bool theater = false)
    {
        // Query only the mounted directories. Looking for every missing
        // animation on disk would repeat the loose-file scan thousands of times.
        int size = 0;
        if (!files.count(file) && MFCD::Offset(file.c_str(),nullptr,nullptr,nullptr,&size) && size > 0 &&
            (theater ? is_theater_image(file.c_str()) : !empty_sheet(file,size)))
            files.emplace(file,file);
    }

    static bool theater_name(const std::string& stem)
    {
        return stem.size() >= 2 && std::strchr("GNCY",stem[0]) && (stem[1] == 'A' || stem[1] == 'T');
    }

    void theater_sheets()
    {
        if (stems.empty()) return;
        // Keep the additional theater archives local to image enumeration.
        // Only look up names from rules and artwork, never scan all TMPs.
        Packages extra;
        for (const auto& info : Theaters) {
            if (&info != &Theaters[THEATER_TEMPERATE])
                for (const auto& file : tiles::theater_archives(info.Name)) extra.optional(file.c_str());
            const auto suffix = std::string(".") + info.Suffix;
            for (const auto& stem : stems) {
                member(stem + suffix,true);
                if (!theater_name(stem)) continue;
                auto variant = stem;
                for (char letter : {info.Letter[0],'G'}) {
                    if (letter == stem[1]) continue;
                    variant[1] = letter;
                    member(variant + suffix,true);
                }
            }
        }
    }

    void sprite(const char* value)
    {
        if (!value || !*value || std::strlen(value) >= _MAX_PATH - 4) return;
        auto stem = upper_name(value);
        const auto dot = stem.find('.');
        if (dot != stem.npos) {
            const auto ext = stem.substr(dot + 1);
            if (ext != "SHP" && std::none_of(std::begin(Theaters),std::end(Theaters),
                    [&](const auto& info) { return ext == info.Suffix; })) return;
            stem.resize(dot);
        }
        if (stem.empty() || stem.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != stem.npos ||
            !stems.insert(stem).second) return;
        member(stem + ".SHP");
        // The original building and animation loaders also try the temperate
        // and generic artwork for these theater-dependent IDs.
        if (theater_name(stem)) {
            stem[1] = 'T';
            member(stem + ".SHP");
            stem[1] = 'G';
            member(stem + ".SHP");
        }
    }

    enum class Source { art, rules, local };

    void read(const char* filename, Source source)
    {
        CCFileClass file(filename);
        if (!file.Is_Available(0)) return;
        const auto size = file.Size();
        CCINIClass ini;
        if (size <= 0 || size > (source == Source::local ? 65536 : 32*1024*1024) ||
            !ini.Load(file,false,false)) return;
        for (auto* section = ini.SectionList.First(); section && section->Is_Valid(); section = section->Next()) {
            const auto name = upper_name(section->Section);
            bool list = name == "INFANTRYTYPES" || name == "BUILDINGTYPES" || name == "VEHICLETYPES" ||
                        name == "AIRCRAFTTYPES" || name == "TERRAINTYPES" || name == "OVERLAYTYPES" ||
                        name == "SMUDGETYPES" || name == "ANIMATIONS";
            if (source == Source::local) {
                list = name == "BUILDINGIMAGES" || name == "BUILDINGBUILDUPS" ||
                       name == "INFANTRYIMAGES" || name == "CAMEOS";
                if (!list) continue;
            }
            // ART can name the sprite by its section alone. Rules and artwork
            // can also redirect it through Image, or refer to separate sheets.
            if (source == Source::art && !list && !ini.Is_Present(section->Section,"Image") &&
                !ini.Get_Bool(section->Section,"Voxel",false)) sprite(section->Section);
            for (auto* entry = section->EntryList.First(); entry && entry->Is_Valid(); entry = entry->Next())
                if (list || image_key(upper_name(entry->Entry))) sprite(entry->Value);
        }
    }
};
} // namespace

Entries images(Packages& packages)
{
    ImageIndex index;
    index.local();
    packages.mount_images();
    for (const auto& image : interface_images) index.member(image.name);
    for (auto filename : {"ARTMD.INI","ART.INI"}) index.read(filename,ImageIndex::Source::art);
    for (auto filename : {"RULESMD.INI","RULES.INI"}) index.read(filename,ImageIndex::Source::rules);
    if (!index.trial.empty()) index.read(index.trial.c_str(),ImageIndex::Source::local);
    index.theater_sheets();
    Entries entries;
    entries.reserve(index.files.size());
    for (const auto& file : index.files) entries.push_back({file.second,file.second});
    return entries;
}

Entries custom_campaigns()
{
    Entries entries;
    scan(entries,{".campaign"});
    return entries;
}

Entries saves()
{
    Entries entries;
    scan(entries,{".sav"});
    return entries;
}

int list_content()
try {
    Packages packages;
    packages.mount_core();
    auto show = [](const char* kind, const Entries& entries) {
        std::printf("%s (%zu)\n",kind,entries.size());
        for (auto& item : entries) {
            std::printf("  %s",item.path.c_str());
            if (item.label != item.path) std::printf("  %s",item.label.c_str());
            if (!item.briefing.empty()) {
                auto line = item.briefing;
                for (char& c : line) if (c == '\r' || c == '\n') c = ' ';
                std::printf("  Briefing / %s", line.c_str());
            }
            std::putchar('\n');
        }
    };
    auto available = modes();
    if (!available.empty()) show("Game modes",available);
    show("Maps",maps(packages));
    show("Movies",movies(packages));
    auto voxels = models();
    if (!voxels.empty()) show("Models",voxels);
    auto pictures = images(packages);
    if (!pictures.empty()) show("Images",pictures);
    show("Saves",saves());
    auto recordings = replays();
    if (!recordings.empty()) show("Replays",recordings);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"ra2: %s\n",e.what());
    return 1;
}
} // namespace ra2::game
