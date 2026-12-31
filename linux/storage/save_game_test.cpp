// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <cstdio>
#include <vector>
#include <cstdlib>
#include <cstring>
#include "check_save.h"
#include "file_path.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "cell.h"
#include "_tactica.h"
#include "components.h"
#include "enviro.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "ccini.h"
#include "xstraw.h"
#include "astar.h"
#include "infatype.h"
#include "ilocos.h"
#include "ilinkstm.h"
#include "isun.h"
#include "_logic.h"
#include "rules.h"
#include "scenario.h"
#include "saveload.h"
#include "savever.h"
#include "session.h"
#include "swizzle.h"
#include "tactical.h"
#include "walk.h"
#include "vein.h"
#include "winstub.h"

void Clean_Up_RMCache();
bool RegisterClasses();
int Audio_Init(int);
void Init_Vocs(INIClass&);
void Audio_Shutdown();
HRESULT Load_Vector(IStream*);
bool Load_Saved_Objects(IStream*);
_COM_SMARTPTR_TYPEDEF(ILinkStream, __uuidof(ILinkStream));
extern DynamicVectorClass<DWORD> RegisteredClasses;
extern DWORD dwRegisterTiberianSun;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
    std::abort(); } } while (false)

namespace {
constexpr auto path = "Roundtrip.sav";
constexpr auto title = L"\u5730\u56fe\u5b58\u6863";
constexpr auto house_name = L"Test house";

using Bytes = std::vector<unsigned char>;

void sample(const WCHAR* name, int version, const Bytes& payload)
{
    constexpr DWORD create = STGM_SHARE_EXCLUSIVE | STGM_READWRITE | STGM_CREATE;
    IStoragePtr doc;
    CHECK(StgCreateDocfile(name, create, 0, &doc) == S_OK);
    SaveVersionInfo info;
    info.Set_Version(1);
    info.Set_Internal_Version(version);
    info.Set_Scenario_Description(title);
    info.Set_Player_House(house_name);
    info.Set_Player_Name("Player");
    info.Set_Executable_Name("SUN.EXE");
    info.Set_Campaign_Number(-1);
    info.Set_Scenario_Number(17);
    info.Set_Game_Type(7);
    const SYSTEMTIME utc{2044, 2, 0, 29, 3, 4, 5, 0};
    FILETIME when{};
    CHECK(SystemTimeToFileTime(&utc, &when));
    info.Set_Last_Time(when);
    CHECK(info.Save(doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->CreateStream(L"CONTENTS", create, 0, 0, &content) == S_OK);
    CHECK(content->Write(payload.data(), payload.size(), nullptr) == S_OK);
    content.Release();
    CHECK(doc->Commit(0) == S_OK);
}

void sample(const WCHAR* name, int version, bool broken)
{
    // A complete container with no serialized game objects.
    Bytes block{8,0,0,0, 4,0,0,0, 21,'t','e','s','t',17,0,0};
    if (broken) block[0] = 9;
    sample(name, version, block);
}

// Corrupt copies only. The original save must still reproduce the
// exact remaining trajectory in a separate process.
void reject_bad_saves(InfantryClass& unit, HouseClass& owner)
{
    IStoragePtr doc;
    CHECK(StgOpenStorage(L"Roundtrip.sav", nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->OpenStream(L"CONTENTS", nullptr, STGM_SHARE_EXCLUSIVE, 0, &content) == S_OK);
    STATSTG stat{};
    CHECK(content->Stat(&stat, STATFLAG_NONAME) == S_OK);
    Bytes bytes(stat.cbSize.QuadPart);
    CHECK(content->Read(bytes.data(), bytes.size(), nullptr) == S_OK);
    unsigned last = 0;
    for (unsigned pos = 0; pos < bytes.size();) {
        last = pos;
        CHECK(bytes.size() - pos >= 8);
        std::uint32_t size;
        std::memcpy(&size, bytes.data() + pos, 4);
        CHECK(size && size <= bytes.size() - pos - 8);
        pos += size + 8;
    }
    CHECK(last > 0);
    sample(L"partial.sav", ExpectedGameVersion, Bytes(bytes.begin(), bytes.end() - 1));
    sample(L"short.sav", ExpectedGameVersion, Bytes(bytes.begin(), bytes.begin() + last));
    sample(L"empty.sav", ExpectedGameVersion, false);
    sample(L"old.sav", 178328, bytes);
    CHECK(!ra2::storage::inspect_save("partial.sav", true).verified);
    CHECK(ra2::storage::inspect_save("short.sav", true).verified);

    const auto pos = unit.Get_Coord();
    const auto scenario = ScenarioActive, tactical = TacticalActive;
    ScenarioActive = TacticalActive = true;
    for (auto name : {"absent.sav", "partial.sav", "short.sav", "empty.sav", "old.sav"}) {
        CHECK(!Load_Game(name, true));
        CHECK(!Load_Game(name));
        CHECK(ScenarioActive && TacticalActive && Frame == 235 && Scen->Scenario == 42);
        CHECK(PlayerPtr == &owner && Session.Type == GAME_NORMAL);
        CHECK(Infantry.Count() == 1 && Infantry[0] == &unit && unit.Strength == 121);
        CHECK(unit.Get_Coord() == pos && unit.NavCom == Scen->Get_Waypoint_CellClass(1));
        CHECK(unit.Locomotion->Is_Moving());
    }
    ScenarioActive = scenario;
    TacticalActive = tactical;
}

void inspect_saves(const char* external)
{
    using namespace ra2::storage;
    CHECK(ra2::files::set_root("."));
    const auto root = ra2::files::game_root();
    const auto preview = inspect_save(external);
    CHECK(preview.error.empty() && !preview.verified && !preview.blocks && !preview.bytes);
    CHECK(preview.compatibility == SaveCompatibility::linux_build && preview.version == 1);
    CHECK(preview.description == u8"\u5730\u56fe\u5b58\u6863" && preview.house == "Test house");
    CHECK(preview.scenario == 42 && preview.campaign == 1 && preview.game_type == GAME_NORMAL);
    CHECK(preview.saved_at.size() == 19);
    const auto full = inspect_save(external, true);
    CHECK(full.error.empty() && full.verified && full.blocks && full.bytes);
    CHECK(full.saved_at == preview.saved_at && full.description == preview.description);
    CHECK(ra2::files::game_root() == root);
    WCHAR wide[4096];
    CHECK(ra2_mb_to_wide(external, -1, wide, 4096));
    IStoragePtr denied;
    CHECK(FAILED(StgOpenStorage(wide, nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &denied)));
    CHECK(inspect_save("roundtrip.SAV").error.empty());
    CHECK(!inspect_save("oversize.sav").error.empty());
    CHECK(!inspect_save("bad.sav").error.empty());
    CHECK(!inspect_save("missing.sav").error.empty());

    sample(L"Win.sav", 178328, false);
    const auto win = inspect_save("WIN.SAV", true);
    CHECK(win.error.empty() && win.compatibility == SaveCompatibility::windows);
    CHECK(win.verified && win.blocks == 1 && win.bytes == 4 && win.internal_version == 178328);
    CHECK(win.campaign == -1 && win.scenario == 17 && win.game_type == 7);
    CHECK(win.saved_at == "2044-02-29 03:04:05"); // run with TZ=UTC0
    sample(L"Broken.sav", 1024, true);
    const auto broken = inspect_save("broken.sav");
    CHECK(broken.error.empty() && !broken.verified && broken.compatibility == SaveCompatibility::unknown);
    const auto checked = inspect_save("broken.sav", true);
    CHECK(!checked.verified && checked.error == "invalid compressed CONTENTS stream");
}

constexpr char source[] =
    "[Clear]\r\nFoot=1\r\nWheel=1\r\nFloat=0\r\n"
    "[Water]\r\nFoot=0\r\nWheel=0\r\nFloat=1\r\n"
    "[Waypoints]\r\n0=18013\r\n1=20022\r\n";

void finish_walk(InfantryClass& unit)
{
    CHECK(unit.Locomotion->Is_Moving());
    CHECK(unit.NavCom == Scen->Get_Waypoint_CellClass(1));
    int frames = 0;
    do {
        const auto pos = unit.Get_Coord();
        std::printf("%d %d %d %d\n", int(Frame), pos.X, pos.Y, pos.Z);
        ++Frame;
        CHECK(++frames < 500);
    } while (unit.Locomotion->Process());
    CHECK(unit.Get_Cell() == Scen->Get_Waypoint_Cell(1));
    unit.Locomotion->Mark_All_Occupation_Bits(MARK_UP);
    unit.Locomotion->Limbo();
    unit.Assign_Destination(nullptr);
}

void save()
{
    CCINIClass ini;
    BufferStraw data(source, sizeof(source) - 1);
    CHECK(ini.Load(data, false) && Rule->Land_Types(ini));
    Map.MapClass::Set_Map_Dimensions(Rect(0, 0, 24, 20), true, 0, false);
    Scen->Read_Waypoints(ini);
    Map.Fresh_Map();
    Map.Zone_Reset();
    Map.Reset_All_Subzones();
    VeinholeMonsterClass::Init_Vein_Growth_System(true);
    HouseTypeClass country("Country");
    country.UIName = house_name;
    HouseClass owner(&country);
    PlayerPtr = &owner;
    InfantryTypeClass type("TestInfantry");
    type.Locomotor = CLSID_WalkLocomotion;
    type.MaxSpeed = MPH_MEDIUM;
    InfantryClass unit(&type, &owner);
    unit.Set_Coord(Scen->Get_Waypoint_Coord(0));
    Map.MapClass::Set_Local_Dimensions(Rect(2, 2, 20, 12));
    Map.Fresh_Map();
    unit.Strength = 121;
    Frame = 200;
    Scen->Campaign = static_cast<CampaignType>(1);
    Scen->Scenario = 42;
    Scen->Theater = THEATER_TEMPERATE;
    Session.Type = GAME_NORMAL;
    unit.Assign_Destination(Scen->Get_Waypoint_CellClass(1));
    for (int i = 0; i < 35; ++i) {
        ++Frame;
        CHECK(unit.Locomotion->Process());
    }
    CHECK(Save_Game(path, title));
    reject_bad_saves(unit, owner);
    VeinholeMonsterClass::Clear_Global_Data();
    CHECK(!Save_Game(path, L"Failed"));
    finish_walk(unit);
    PlayerPtr = nullptr;
}
void load()
{
    SaveVersionInfo info;
    CHECK(Get_Savefile_Info(path, &info));
    CHECK(!wcscmp(info.Get_Scenario_Description(), title));
    CHECK(!wcscmp(info.Get_Player_House(), house_name));
    CHECK(info.Get_Scenario_Number()==42);
    CHECK(info.Get_Campaign_Number()==1);
    CHECK(info.Get_Game_Type()==GAME_NORMAL);
    CHECK(info.Get_Internal_Version()==int(ExpectedGameVersion));
    IStoragePtr doc;
    CHECK(StgOpenStorage(L"Roundtrip.sav", nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->OpenStream(L"CONTENTS", nullptr, STGM_SHARE_EXCLUSIVE, 0, &content) == S_OK);
    ILinkStreamPtr link;
    CHECK(link.CreateInstance(CLSID_CompressStream, nullptr, CLSCTX_INPROC | CLSCTX_LOCAL_SERVER) == S_OK);
    CHECK(link->Link_Stream(content) == S_OK);
    IStreamPtr stream(link);
    Session.Type = static_cast<GameType>(info.Get_Game_Type());
    CHECK(Swizzler.Reset()==S_OK);
    Scen->Load(stream);
    CHECK(Scen->Scenario==42 && Scen->Campaign==1 && Scen->Theater==THEATER_TEMPERATE);
    CHECK(Environment.Load(stream)==S_OK);
    Rule->Load(stream);
    CHECK(Load_Vector(stream)==S_OK); // animation types
    CHECK(Map.Load_State(stream)==S_OK);
    CHECK(Load_Saved_Objects(stream));
    CHECK(link->Unlink_Stream(nullptr)==S_OK);
    CHECK(Swizzler.Reset()==S_OK);
    CHECK(Frame == 235);
    CHECK(Houses.Count()==1 && Houses[0]==PlayerPtr);
    CHECK(HouseTypes.Count()==1 && HouseTypes[0]==PlayerPtr->Class);
    CHECK(!std::strcmp(PlayerPtr->Class->Name(), "Country"));
    CHECK(InfantryTypes.Count()==1 && Infantry.Count()==1);
    CHECK(Infantry[0]->Class==InfantryTypes[0] && Infantry[0]->Strength==121);

    CHECK(Infantry[0]->Owner_HouseClass()==PlayerPtr);
    CHECK(Infantry[0]->Locomotion != nullptr);
    Search.Update_Map_Dimensions(Map.PlayRect);
    finish_walk(*Infantry[0]);
    delete Infantry[0];
    delete InfantryTypes[0];
    delete PlayerPtr;
    PlayerPtr = nullptr;
    delete HouseTypes[0];
}
}

int main(int argc, char** argv)
{
    if (argc == 2 && !std::strcmp("--clean-cache", argv[1])) {
        Clean_Up_RMCache();
        return 0;
    }
    ProgramInstance = GetModuleHandleA(nullptr);
    CHECK(SUCCEEDED(OleInitialize(nullptr)));
    if (argc == 3 && !std::strcmp("--inspect", argv[1])) {
        inspect_saves(argv[2]);
        OleUninitialize();
        return 0;
    }
    ra2::EngineComponents components;
    CHECK(components && !RegisterClasses());
    CHECK(Audio_Init(0));
    INIClass audio;
    Init_Vocs(audio);
    Rule = new RulesClass;
    Scen = new ScenarioClass;
    TacticalMap = new Tactical;
    Map.MapClass::One_Time();
    if (argc == 2 && !std::strcmp("--load", argv[1])) load();
    else save();
    Map.Free_Cells();
    Map.Shutdown();
    Map.Array.Clear();
    delete TacticalMap;
    TacticalMap = nullptr;
    delete Scen;
    Scen = nullptr;
    delete Rule;
    Rule = nullptr;
    for (int i = 0; i < RegisteredClasses.Count(); ++i)
        CHECK(CoRevokeClassObject(RegisteredClasses[i]) == S_OK);
    RegisteredClasses.Clear();
    CHECK(RevokeActiveObject(dwRegisterTiberianSun, nullptr) == S_OK);
    Audio_Shutdown();
    OleUninitialize();
}
