// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine_session.h"
#include "../files/installed_release.h"
#include "art_profile.h"
#include <array>
#include "trial.h"
#include "../map/tiles/tiles.h"
#include "../map/objects/scenery.h"
#include "../map/objects/trial_images.h"
#include "../map/voxel/vehicle.h"
#include <filesystem>
#include <fstream>
#include "../font/localization.h"
#include "game_archive.h"
#include "game_directory.h"
#include <stdexcept>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "always.h"
#include "bitfont.h"
#include "cd.h"
#include "playcd.h"
#include "command.h"
#include "_command.h"
#include "index.h"
#include "theme.h"
#include "movie.h"
#include "ccini.h"
#include "ccfile.h"
#include "keyboard.h"
#include "winstub.h"
#include "_surface.h"
#include "dsurface.h"
#include "_rect.h"
#include "window.h"
#include "_rules.h"
#include "rules.h"
#include "multiplayer.h"
#include "_xmouse.h"
#include "wwmous.h"
#include "zbuffer.h"
#include "abuffer.h"
#include "_tactica.h"
#include "tactical.h"
#include "_map.h"
#include "_voxel.h"
#include "scenario.h"
#include "init.h"
#include "campaign.h"
#include "globals.h"
#include "goptions.h"
#include "ldprgmgr.h"
#include "isotype.h"
#include "animtype.h"
#include "cell.h"
#include "scheme.h"
#include "lightcon.h"
#include "session.h"
#include "convert.h"
#include "_convert.h"
#include "_palette.h"
#include "palette.h"
#include "_mixfile.h"
#include "mixfile.h"
#include "voxdrsys.h"
#include "stringtable.h"

extern KeyboardClass* Keyboard;
extern bool WindowedMode;
extern MFCD *DAT_00884DF8, *DAT_00884DFC, *DAT_00884E48, *DAT_00884E4C, *DAT_00884E50, *DAT_00884E54;
extern MFCD *DAT_00884E70, *DAT_00884E74, *DAT_00884E78;
extern int AudioAllowed;
void FUN_0072F330();
void SchemeLibrary_Free();
void Mono_Window_Init(HINSTANCE, HWND, bool);
void Mono_Window_Shutdown();
bool Bootstrap();
void FUN_005312A0();
bool Init_Secondary_Mixfiles();
bool Init_Render_Mixfiles();
bool Init_Bulk_Data();
void Init_Game_Modes();
void Free_Game_Modes();
int Game_Mode_Total();
extern VoxelDataStruct DropPodVoxel;
extern MFCD *DAT_00884E38,*DAT_00884E3C,*DAT_00884E40,*DAT_00884E44,*DAT_00884E18,*DAT_00884E14,
    *DAT_00884E28,*DAT_00884E24,*DAT_00884E60,*DAT_00884E64,*DAT_00884DD8,*DAT_00884E2C;
void FUN_0072AC40();
void Audio_Shutdown();
void FUN_007510D0(INIClass&);
void Free_Vocs();
void __fastcall FUN_00753000(INIClass&);
void Speech_Free_All();
void Free_Mouse_Shapes();
void SHPFreeAll();
void SHPUnloadAll();
bool Init_Rules(bool choose);
void Init_Campaigns();

namespace {
// Keep the event names available even without a sound card. The original
// rules load the same sound indices on both LAN peers and across savegames.
struct EngineSounds {
    EngineSounds()
    {
        INIClass effects;
        CCFileClass file("SOUNDMD.INI");
        if (file.Is_Available()) effects.Load(file);
        FUN_007510D0(effects);
        INIClass notices;
        CCFileClass speech("EVAMD.INI");
        if (speech.Is_Available() && notices.Load(speech)) FUN_00753000(notices);
        Options.Set_Sound_Volume(Options.SoundVolume, false);
        Options.Set_Voice_Volume(Options.VoiceVolume, false);
    }
    ~EngineSounds()
    {
        Speech_Free_All();
        Free_Vocs();
    }
};

struct Startup {
    std::unique_ptr<RulesClass> rules;
    std::unique_ptr<ScenarioClass> scenario;
    int existing_speech = ExpandSpeechMix.Count();
    int existing_anim = AnimTypes.Count();
    bool started = false;

    bool display(bool audio, int width = 800, int height = 600)
    {
        if (!ra2::window::initialize()) return false;
        ProgramInstance = GetModuleHandleA(nullptr);
        MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
        // Emergency_Exit can run Prog_End during archive loading. That path
        // also owns the engine's heap-allocated keyboard and clears its pointer.
        Keyboard = new KeyboardClass;
        Rule = rules.get();
        Scen = scenario.get();
        WindowedMode = GameInFocus = HicolorFlag = true;
        Create_Main_Window(ProgramInstance, SW_SHOWNORMAL, width, height);
        if (!MainWindow) return false;
        Prep_Direct_Draw();
        if (!DirectDrawObject || !Set_Video_Mode(MainWindow,width,height,16)) return false;
        VisibleRect = Rect(0,0,width,height);
        // Change_Display_Mode replaces the primary surface. The engine's
        // current pointer is the one to release on shutdown.
        auto* primary = DSurface::Create_Primary();
        if (!primary) return false;
        VisibleSurface = primary;
        const Rect composite(0,0,width-160,height);
        Allocate_Surfaces(VisibleRect,composite,composite,Rect(0,0,160,height),false);
        LogicalSurface = HiddenSurface;
        DepthBuffer = new ZBuffer(Rect(0,0,480,480));
        DepthBuffer->Set_Scroll(ZBUFFER_MAX);
        AlphaBuffer = new ABuffer(Rect(0,0,480,480));
        MouseCursor = new WWMouseClass(primary,MainWindow);
        MouseCursor->Hide_Mouse();
        AudioAllowed = audio;
        Options.ScreenWidth = width;
        Options.ScreenHeight = height;
        Mono_Window_Init(ProgramInstance,MainWindow,false);
        started = true;
        return true;
    }

    ~Startup()
    {
        if (started) {
            LoadProgressMgr::Destroy();
            FUN_0072F330();
            // Init_Bulk_Data calls Session.One_Time even when no match starts.
            Session.Free_Scenario_Descriptions();
            // Each local YRO adds a mounted archive outside ExpandMix.
            while (ExpandSpeechMix.Count() > existing_speech) {
                const int i = ExpandSpeechMix.Count() - 1;
                delete ExpandSpeechMix[i];
                ExpandSpeechMix.Delete_Index(i);
            }
            Free_Game_Modes();
            if (TacticalMap) Map.Shutdown();
            Map.Array.Clear();
            while (IsometricTileTypes.Count()) delete IsometricTileTypes[0];
            while (IsometricTileTypeClass::TileInsertTypes.Count()) {
                delete IsometricTileTypeClass::TileInsertTypes[0];
                IsometricTileTypeClass::TileInsertTypes.Delete_Index(0);
            }
            InvalidCell.Drawer = nullptr;
            for (int i=0; i<TileDrawers.Count(); ++i) delete TileDrawers[i];
            TileDrawers.Clear();
            IsometricTileTypeClass::Clear_Z_Shapes();
            while (ColorSchemes.Count()) delete ColorSchemes[0];
            SchemeLibrary_Free();
            delete TacticalMap;
            TacticalMap = nullptr;
            while (Campaigns.Count()) delete Campaigns[0];
            // Audio_Visual_Rules can create animation types (e.g. Smoke)
            // even when an installation check never opens a scenario.
            while (AnimTypes.Count() > existing_anim) delete AnimTypes[AnimTypes.Count()-1];
            delete RuleINI;
            RuleINI = nullptr;
            AIINI.Clear();
            ArtINI.Clear();
            // RulesClass::Do_Movies duplicates each entry from ARTMD.INI.
            for (int i = 0; i < Movies.Count(); ++i) std::free(const_cast<char*>(Movies[i]));
            Movies.Clear();
            StringTable::Unload();
            if (BitText::Instance) {
                Audio_Shutdown();
                FUN_0072AC40();
            }
            Mono_Window_Shutdown();
            delete MouseCursor;
            MouseCursor = nullptr;
            Free_Mouse_Shapes();
            delete DepthBuffer;
            DepthBuffer = nullptr;
            delete AlphaBuffer;
            AlphaBuffer = nullptr;
            SHPFreeAll();
            SHPUnloadAll();
            MixFileClass::DestroyCache();
            for (auto mix : {&DAT_00884E70,&DAT_00884E74,&DAT_00884E78,
                &DAT_00884E38,&DAT_00884E3C,&DAT_00884E40,&DAT_00884E44,&DAT_00884E18,
                &DAT_00884E14,&DAT_00884E28,&DAT_00884E24,&DAT_00884E60,&DAT_00884E64,&DAT_00884DD8,
                &DAT_00884E2C,&ScoresMix,&DAT_00884E54,&DAT_00884E50,&DAT_00884E4C,&DAT_00884E48,&DAT_00884DFC,&DAT_00884DF8}) {
                delete *mix;
                *mix = nullptr;
            }
            while (ExpandMix.Count()) {
                delete ExpandMix[0];
                ExpandMix.Delete_Index(0);
            }
            TiberiumDrawer = nullptr;
            for (auto p : {&TerrainDrawer,&AnimDrawer,&NormalDrawer,&VoxelDrawer,&CameoDrawer,&MouseDrawer}) {
                delete *p;
                *p = nullptr;
            }
            delete BitText::Instance;
            BitText::Instance = nullptr;
            LogicalSurface = nullptr;
            const Rect empty(0,0,0,0);
            Allocate_Surfaces(empty,empty,empty,empty,false);
        }
        delete VisibleSurface;
        VisibleSurface = nullptr;
        PaletteSurface = nullptr;
        Reset_Video_Mode();
        if (MainWindow) DestroyWindow(MainWindow);
        delete Keyboard;
        Keyboard = nullptr;
        Scen = nullptr;
        Rule = nullptr;
        ra2::window::shutdown();
    }
};
} // namespace

bool RegisterClasses();
extern DynamicVectorClass<DWORD> RegisteredClasses;
extern DWORD DAT_00B0BCEC;
struct SessionClasses {
    ~SessionClasses() {
        for (int i = 0; i < RegisteredClasses.Count(); ++i)
            CoRevokeClassObject(RegisteredClasses[i]);
        RegisteredClasses.Clear();
        RevokeActiveObject(DAT_00B0BCEC, nullptr);
        OleUninitialize();
    }
};


namespace ra2::game {
namespace {
int failure(int status, const char* detail)
{
    std::fprintf(stderr,"ra2: %s\n",detail);
    return status;
}

bool installed_strings()
try {
    const auto bytes = read_resource("RA2MD.CSF",32*1024*1024);
    const auto count = validate_csf(bytes);
    std::printf("ra2: RA2MD.CSF: %u labels\n",count);
    return true;
} catch (const std::exception& e) {
    std::fprintf(stderr,"ra2: RA2MD.CSF: %s\n",e.what());
    return false;
}

bool load_render_archives()
{
    bool valid = Init_Render_Mixfiles();
    // Check the actual objects in load order. A loose file can override a
    // nested copy, and a truncated directory leaves a non-null empty MIX.
    const struct { const MFCD* mix; const char* name; } required[] = {
        {DAT_00884E38,"CONQMD.MIX"}, {DAT_00884E3C,"CONQUER.MIX"},
        {DAT_00884E40,"CAMEOMD.MIX"}, {DAT_00884E44,"CAMEO.MIX"}
    };
    for (const auto& item : required) {
        if (item.mix && item.mix->Entry_Count() > 0) continue;
        std::fprintf(stderr,"ra2: missing or invalid %s\n",item.name);
        valid = false;
        if (!item.mix) break; // The engine did not try the remaining files.
    }
    return valid;
}

// Diagnostics scan all local archive numbers. A normal game still uses the
// engine's own disk selection and media checks.
int inspect_archives(Packages& packs)
{
    int errors = 0;
    auto missing = [&](const char* file) {
        std::fprintf(stderr,"ra2: missing or invalid %s\n",file);
        ++errors;
    };
    if (!DAT_00884E18 || !DAT_00884E18->Entry_Count()) missing("GENERMD.MIX");
    if (!DAT_00884E14 || !DAT_00884E14->Entry_Count()) missing("GENERIC.MIX");
    if (!DAT_00884E28 || !DAT_00884E28->Entry_Count()) missing("ISOGENMD.MIX");
    if (!DAT_00884E24 || !DAT_00884E24->Entry_Count()) missing("ISOGEN.MIX");
    auto scan = [&](const char* prefix) { return packs.mount_disks(prefix); };
    const int maps = scan("MAPSMD");
    scan("MAPS");
    if (!maps) missing("MAPSMDnn.MIX");
    if (!packs.optional("MULTIMD.MIX")) missing("MULTIMD.MIX");
    packs.optional("MULTI.MIX");
    if (!packs.mount_themes()) missing("THEMEMD.MIX / THEME.MIX");
    int movies = scan("MOVMD");
    movies += scan("MOVIES");
    if (!movies) missing("MOVMDnn.MIX / MOVIESnn.MIX");
    std::printf("ra2: local archives: %d maps, %d movies\n",maps,movies);
    return errors;
}

int report_install(int problems)
{
    // Use the same file and MIX precedence as the game. A directory entry
    // alone does not show that a map opens. Do not parse the whole terrain.
    enum class MapStatus { missing, unreadable, local };
    auto map_status = [](const char* name) {
        if (!name || !*name) return MapStatus::missing;
        CCFileClass file(name);
        if (!file.Is_Available(0)) return MapStatus::missing;
        unsigned char first;
        return file.Open() && file.Size() > 0 && file.Read(&first, 1) == 1
               ? MapStatus::local : MapStatus::unreadable;
    };
    std::printf("ra2: sections: rules=%d, art=%d, AI=%d\n",RuleINI->Section_Count(),
                ArtINI.Section_Count(),AIINI.Section_Count());
    std::printf("ra2: campaigns=%d, multiplayer modes=%d\n",Campaigns.Count(),Game_Mode_Total());
    int available = 0;
    for (int i = 0; i < Session.Scenarios.Count(); ++i) {
        const char* name = Session.Scenarios[i]->Get_Filename();
        if (map_status(name) == MapStatus::local) ++available;
    }
    std::printf("ra2: skirmish maps locally available: %d/%d\n",available,Session.Scenarios.Count());
    // A scenario index is optional, and individual maps may be absent.
    if (Session.Scenarios.Count() && !available) {
        std::fputs("ra2: no registered skirmish maps are readable locally\n",stderr);
        ++problems;
    }
    if (Campaigns.Count() == 0) {
        std::fputs("ra2: no campaigns found in BATTLEMD*.INI\n",stderr);
        ++problems;
    }
    if (Game_Mode_Total() == 0) {
        std::fputs("ra2: no multiplayer modes found in MPMODESMD.INI\n",stderr);
        ++problems;
    }
    for (int i = 0; i < Campaigns.Count(); ++i) {
        const auto* item = Campaigns[i];
        const auto status = map_status(item->ScenarioName);
        std::printf("ra2: campaign %s: %s (%s)\n",item->Name(),item->ScenarioName,
                    status == MapStatus::local ? "local" :
                    status == MapStatus::unreadable ? "empty or unreadable" : "not found locally");
        if (status != MapStatus::local) ++problems;
    }
    for (const auto* name : {"SOUNDMD.INI","EVAMD.INI","THEMEMD.INI"}) {
        CCFileClass file(name);
        INIClass ini;
        if (file.Is_Available() && ini.Load(file) && ini.Section_Count()) continue;
        std::fprintf(stderr,"ra2: missing or invalid %s\n",name);
        ++problems;
    }
    std::printf("ra2: local startup check: %d errors\n",problems);
    return problems ? 1 : 0;
}

// Mount local archives only while loading the display data. No game types or
// map rules are added to the generated trial.
template<class Load>
bool with_art_directory(const char* directory, const std::string& theater, Load load)
{
    const auto previous = std::filesystem::current_path();
    if (!platform::set_game_directory(directory)) {
        std::fputs("ra2: cannot open local art directory\n", stderr);
        return true;
    }
    try {
        Packages source;
        source.mount_core();
        if (theater == "TEMPERATE") source.mount_images();
        else for (const auto& file : tiles::theater_archives(theater.c_str())) source.optional(file.c_str());
        load();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ra2: cannot load local art: %s\n", error.what());
    }
    return platform::set_game_directory(previous.c_str());
}

bool field_art(std::unique_ptr<tiles::FieldArt>& art, unsigned chapter)
{
    const char* directory = std::getenv(("RA2_TRIAL_TILE_DIR_" + std::to_string(chapter)).c_str());
    if (!directory || !*directory) return true;
    std::ifstream binding(chapter ? "trial-tiles-" + std::to_string(chapter) + ".txt" : "trial-tiles.txt");
    std::string theater;
    if (!(binding >> theater)) return true;
    if (!with_art_directory(directory, theater, [&] {
        art = std::make_unique<tiles::FieldArt>(*VisibleSurface, theater.c_str(), binding, chapter);
    })) return false;
    if (!art || !art->count()) {
        std::puts("ra2: missing terrain art or palette, using generated tiles");
        art.reset();
    } else {
        std::printf("ra2: local %s terrain art for %d cells\n", theater.c_str(), art->count());
    }
    return true;
}

bool field_scenery(std::unique_ptr<objects::FieldScenery>& art, unsigned chapter)
{
    const auto suffix = std::to_string(chapter);
    const char* local = std::getenv(("RA2_TRIAL_SCENERY_DIR_" + suffix).c_str());
    if (!local || !*local) return true;
    const char* game = std::getenv("RA2_TRIAL_SCENERY_GAME_DIR");
    const auto path = chapter ? "trial-civilians-" + suffix + ".txt" : "trial-civilians.txt";
    std::ifstream binding(path);
    std::string theater;
    if (!(binding >> theater)) return true;
    auto bank = std::make_unique<objects::FieldScenery>(theater.c_str(), binding);
    auto load = [&] { bank->load(*VisibleSurface); };
    if (bank->missing() && !with_art_directory(local, theater, load)) return false;
    std::error_code error;
    if (bank->missing() && game && *game && std::strcmp(local, game) &&
        !std::filesystem::equivalent(local, game, error) && !with_art_directory(game, theater, load))
        return false;
    if (bank->attach(chapter)) art = std::move(bank);
    return true;
}

// Check the data that the original engine actually uses, including the
// selected language and expansion packs, graphics, rules and bulk resources.
// Only the generated trials have fixed test values and model dimensions.
enum class Source { trial, installed };
int load_engine(Source source, bool audio, const std::function<void()>& bind_effects, const std::function<int()>& play)
{
    const bool trial = source == Source::trial;
    ProgramInstance = GetModuleHandleA(nullptr);
    if (FAILED(OleInitialize(nullptr))) return failure(1,"could not initialize OLE");
    SessionClasses factories;
    if (RegisterClasses()) return failure(1,"could not register engine classes");
    Packages packages;
    if (!trial) {
        packages.optional("LANGMD.MIX");
        packages.optional("LANGUAGE.MIX");
    }
    Startup game;
    game.rules = std::make_unique<RulesClass>();
    game.scenario = std::make_unique<ScenarioClass>();
    int width = 800, height = 600;
    if (trial) {
        if (const char* value = std::getenv("RA2_TRIAL_WIDTH")) width = std::atoi(value);
        if (const char* value = std::getenv("RA2_TRIAL_HEIGHT")) height = std::atoi(value);
        if (!ra2::game::trial_resolution(width, height))
            return failure(2,"unsupported trial display size");
        if (width != 800 || height != 600) std::printf("ra2: trial display %dx%d\n",width,height);
    }
    if (!game.display(audio,width,height)) return failure(1,"could not initialize the display");
    std::array<std::unique_ptr<tiles::FieldArt>, 17> terrain;
    std::array<std::unique_ptr<objects::FieldScenery>, 17> scenery;
    std::unique_ptr<objects::TrialArt> images;
    std::unique_ptr<voxel::Vehicles> vehicles;
    if (trial) {
        // An explicit selection takes precedence over the per-directory
        // profile, which in turn takes precedence over a loose TRIALART.INI.
        const char* directory = std::getenv("RA2_TRIAL_MODEL_DIR");
        CCINIClass choices;
        bool selected = false;
        if (const auto* file = std::getenv("RA2_TRIAL_ART_INI"); file && *file) {
            if (!import_art_profile(choices,file))
                return failure(2,"invalid local art configuration");
            selected = true;
        } else if (const auto* local = std::getenv("RA2_TRIAL_GAME_DIR"); local && *local &&
                   load_art_profile(choices,local)) {
            directory = local;
            selected = true;
        }
        if (directory && *directory) {
            if (!with_art_directory(directory,"TEMPERATE",[&] {
                if (!selected) {
                    CCFileClass file("TRIALART.INI");
                    if (!file.Is_Available() || file.Size() <= 0 || file.Size() > 65536 ||
                        !choices.Load(file,false,false)) return;
                }
                CCINIClass art;
                resolve_unit_art(choices,art);
                images = std::make_unique<objects::TrialArt>(*VisibleSurface,choices,art);
                vehicles = std::make_unique<voxel::Vehicles>(choices);
            })) return failure(1,"cannot return to the trial directory");
        }
        for (unsigned i = 0; i < terrain.size(); ++i) {
            if (!field_art(terrain[i], i) || !field_scenery(scenery[i], i))
                return failure(1,"cannot return to the trial directory");
        }
    }
    if (!Bootstrap()) return failure(2,"could not load startup archives or interface resources");
    if (!TerrainDrawer || !AnimDrawer || !NormalDrawer || !VoxelDrawer || !CameoDrawer ||
        !MouseDrawer || !BitFont::Instance || !BitFont::Instance->InternalPTR)
        return failure(3,"incomplete engine graphics or font");
    if (trial && (GamePalette[1].Get_Red() != 12 || GamePalette[1].Get_Blue() != 20 ||
                  VoxelPaletteTranslateTable[31][102] != 102)) return 3;
    if (!trial && !installed_strings()) return 4;
    const bool localized_trial = trial && i18n::chinese() && CCFileClass("TRIALZH.CSF").Is_Available();
    if (!StringTable::LoadFile(localized_trial ? "TRIALZH.str" : "RA2MD.str"))
        return failure(4, localized_trial ? "could not load TRIALZH.CSF" : "could not load RA2MD.CSF");
    if (bind_effects) bind_effects();
    EngineSounds sounds;
    // --check-install always checks the default set, even with local alternatives.
    if (!Init_Rules(trial)) return failure(4,"could not load rules or ARTMD.INI");
    if (!RuleINI || !RuleINI->Section_Count()) return failure(4,"missing or empty RULESMD.INI");
    if (!ArtINI.Section_Count()) return failure(4,"missing or empty ARTMD.INI");
    if (!AIINI.Section_Count()) return failure(4,"missing or empty AIMD.INI");
    if (trial && (RuleINI->Get_Int("General","Sample",0) != 42 || ArtINI.Get_Int("General","Sample",0) != 43 ||
                  AIINI.Get_Int("General","Sample",0) != 44)) return 4;
    Init_Campaigns();
    if (trial) {
        auto id = CampaignClass::From_Name("TestMission");
        if (id == CAMPAIGN_NONE || std::strcmp(Campaigns[id]->ScenarioName,"MISSION.MAP")) return 5;
    }
    Init_Game_Modes();
    if (trial) {
        const bool setup = RuleINI->Get_Bool("Trial", "SkirmishDialog", false);
        const int count = setup ? 1 : 2;
        if (Game_Mode_Total()!=count || !MultiplayerGameMode::Get(1)) return 6;
        Init_Game_Modes();
        if (Game_Mode_Total()!=count || !MultiplayerGameMode::Get(setup ? 1 : 0)) return 7;
        Free_Game_Modes();
        if (Game_Mode_Total() != 0) return 8;
    }
    int problems = 0;
    if (trial) {
        if (!Init_Secondary_Mixfiles()) return failure(8,"could not load secondary archives");
    } else {
        if (!load_render_archives()) return 8;
        problems = inspect_archives(packages);
    }
    const auto before = window::presentations();
    FUN_005312A0();
    if (window::presentations() == before) return failure(10,"could not draw the startup screen");
    TacticalMap = new Tactical;
    if (!Init_Bulk_Data() || !DropPodVoxel.VoxLib || !DropPodVoxel.MotLib)
        return failure(9,"could not load bulk game data");
    if (!trial) {
        if (!play) return report_install(problems);
        return play();
    }
    if (DropPodVoxel.VoxLib->Get_Layer_Count() != 1 || DropPodVoxel.MotLib->Get_Frame_Count() != 2)
        return 9;
    const int result = play();
    if (images) images->report();
    if (vehicles) vehicles->report();
    for (unsigned i = 0; i < terrain.size(); ++i) {
        if (scenery[i]) scenery[i]->report(i);
        if (!terrain[i]) continue;
        if (i) std::printf("ra2: chapter %u drew %u local terrain tiles\n", i, terrain[i]->draws());
        else std::printf("ra2: drew %u local terrain tiles\n", terrain[i]->draws());
    }
    return result;
}
} // namespace

int run_trial_engine(bool audio, const std::function<void()>& bind_effects, const std::function<int()>& play)
{
    return load_engine(Source::trial,audio,bind_effects,play);
}

int run_installed_engine(bool audio, const std::function<int()>& play)
{
    files::InstalledRelease release;
    if (!release.steam()) return load_engine(Source::installed,audio,{},play);

    // The official digital release installs the maps and movies locally.
    // Load these with the original engine's local data mode. The optical
    // path and the original startup entry retain their own media handling.
    struct LocalMedia {
        const bool before = CD::Is_Override_Swap();
        const DiskID required = CD::Get_Required_Disk();
        LocalMedia() {
            CD::Override_Swap(true);
            CD::Set_Required_Disk(DISK_LOCAL);
        }
        ~LocalMedia() {
            CD::Override_Swap(before);
            CD::Set_Required_Disk(required);
        }
    } local;
    std::puts("ra2: verified Steam release 1.001, using local media");
    return load_engine(Source::installed,audio,{},play);
}

int check_startup()
{
    ProgramInstance = GetModuleHandleA(nullptr);
    if (FAILED(OleInitialize(nullptr))) return failure(1,"could not initialize OLE");
    SessionClasses factories;
    if (RegisterClasses()) return failure(1,"could not register engine classes");
    const auto required = CD::Get_Required_Disk();
    Packages language;
    language.optional("LANGMD.MIX");
    language.optional("LANGUAGE.MIX");
    if (!installed_strings()) return 4;
    CD::Set_Required_Disk(required);

    Startup game;
    if (!game.display(true)) return failure(1,"could not initialize the display");
    if (!StringTable::LoadFile("RA2MD.str")) return failure(4,"could not load RA2MD.CSF");
    CDFileClass::Set_CD_Drive(CDList.Get_First_CD_Drive());
    // Interface art can request a disc from inside a MIX constructor. Ask
    // here first so that cancelling returns normally, before allocating art.
    if (!CD().Force_Available(DISK_ANY)) return failure(5,"game disc check cancelled");

    char name[] = "ra2";
    char* args[] = {name, nullptr};
    const int result = Init_Game(1,args);
    game.rules.reset(Rule);
    game.scenario.reset(Scen);
    if (!result) {
        std::printf("ra2: Init_Game succeeded, %d campaigns and %d multiplayer modes\n",
                    Campaigns.Count(), Game_Mode_Total());
        Clear_Scenario();
    }
    HotkeyCommands.Clear();
    for (int i = 0; i < AllCommands.Count(); ++i) delete AllCommands[i];
    AllCommands.Clear();
    Theme.Free_Themes();
    Speech_Free_All();
    Free_Vocs();
    if (result == 1) return failure(5,"game disc check cancelled");
    if (result) return failure(6,"Init_Game failed");
    return 0;
}

int check_install()
{
    // The Mac CLI already selected a hidden Cocoa window and Metal.
#ifndef __APPLE__
    setenv("SDL_VIDEO_DRIVER","dummy",1);
    setenv("SDL_RENDER_DRIVER","software",1);
#endif
    setenv("SDL_AUDIO_DRIVER","dummy",1);
    return run_installed_engine(false,{});
}
} // namespace ra2::game
