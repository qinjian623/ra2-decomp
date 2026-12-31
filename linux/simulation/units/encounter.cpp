// SPDX-License-Identifier: GPL-3.0-or-later
#include "checkpoint.h"
#include "battlefield.h"
#include "field.h"
#include "../../storage/memory_stream.h"
#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "_rand.h"
#include "_script.h"
#include "_convert.h"
#include "lightcon.h"
#include "_logic.h"
#include "_surface.h"
#include "_tactica.h"
#include "_warhead.h"
#include "astar.h"
#include "audlist.h"
#include "enviro.h"
#include "swizzle.h"
#include "vein.h"
#include "bullet.h"
#include "bullettype.h"
#include "building.h"
#include "builtype.h"
#include "cell.h"
#include "ccini.h"
#include "classfactory.h"
#include "conquer.h"
#include "ccfile.h"
#include "drive.h"
#include "dsurface.h"
#include "event.h"
#include "factory.h"
#include "house.h"
#include "houstype.h"
#include "ilocos.h"
#include "infantry.h"
#include "infatype.h"
#include "isun.h"
#include "logic.h"
#include "overtype.h"
#include "revent.h"
#include "ramp.hh"
#include "rules.h"
#include "scenario.h"
#include "script.h"
#include "session.h"
#include "tactical.h"
#include "taskforc.h"
#include "team.h"
#include "teamtype.h"
#include "tiberium.h"
#include "tracker.h"
#include "unit.h"
#include "unittype.h"
#include "walk.h"
#include "warhead.h"
#include "weapon.h"
#include "winstub.h"
#include "xstraw.h"

extern const std::pair<LandType, unsigned char>* Practice_Terrain;
extern bool WindowedMode;
extern ListHead Audio_Static_Sound_List;
bool Put_All(IStream*, int);
HRESULT Load_Vector(IStream*);
bool Load_Saved_Objects(IStream*);

namespace ra2::simulation::encounter {
namespace {
// A small, flat test field. No art, audio, rules or units from the retail game.
constexpr char settings[] =
    "[Map]\r\nSize=0,0,24,20\r\nLocalSize=2,2,20,12\r\n"
    "[Clear]\r\nFoot=1\r\nWheel=1\r\nTrack=1\r\nFloat=0\r\n"
    "[Water]\r\nFoot=0\r\nWheel=0\r\nTrack=0\r\nFloat=1\r\n"
    "[ElevationModel]\r\nElevationIncrement=1\r\n"
    "[Radiation]\r\nRadApplicationDelay=15\r\n"
    "[Waypoints]\r\n0=18013\r\n1=20022\r\n";

struct Types {
    BulletTypeClass shell{"TestShell"};
    WarheadTypeClass impact{"TestImpact"};
    WeaponTypeClass weapon{"TestWeapon"};
    UnitTypeClass vehicle{"TestVehicle"};
    InfantryTypeClass infantry{"TestInfantry"};
    HouseTypeClass player{"One"}, opponent{"Two"};

    Types()
    {
        player.UIName = L"Test side";
        shell.IsArcing = true;
        weapon.Bullet = &shell;
        weapon.WarheadPtr = &impact;
        weapon.Attack = 20;
        weapon.Range = 6 * CELL_LEPTON;
        weapon.ROF = 12;
        weapon.MaxSpeed = MPH_MEDIUM;
        weapon.OmniFire = true;
        vehicle.Weapons[0].Weapon = &weapon;
        vehicle.Locomotor = CLSID_DriveLocomotion;
        vehicle.Speed = SPEED_TRACK;
        vehicle.MaxSpeed = MPH_MEDIUM;
        vehicle.ROT = 8;
        vehicle.MaxStrength = 220;
        infantry.Weapons[0].Weapon = &weapon;
        infantry.Locomotor = CLSID_WalkLocomotion;
        infantry.MaxSpeed = MPH_MEDIUM;
        infantry.MaxStrength = 120;
        // InfantryClass::AI advances its action stages even without a sprite.
        for (int i = DO_FIRST; i < DO_COUNT; ++i) infantry.DoControls[i].Count = 4;
    }
};

struct Factories {
    std::vector<DWORD> cookies;

    template<class T>
    bool add(const CLSID& id)
    {
        auto* factory = new TClassFactory<T>;
        factory->AddRef();
        DWORD cookie = 0;
        auto status = CoRegisterClassObject(id, factory, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie);
        factory->Release();
        if (FAILED(status)) return false;
        cookies.push_back(cookie);
        return true;
    }

    bool init(bool loading)
    {
        if (!add<DriveLocomotionClass>(CLSID_DriveLocomotion) ||
            !add<WalkLocomotionClass>(CLSID_WalkLocomotion) ||
            !add<BulletClass>(CLSID_BulletClass)) return false;
        // OleLoadFromStream also creates the map, houses and unit types.
        return !loading || (add<Tactical>(CLSID_TacticalMapClass) &&
            add<CellClass>(CLSID_CellClass) && add<HouseTypeClass>(CLSID_HouseTypeClass) &&
            add<HouseClass>(CLSID_HouseClass) && add<UnitTypeClass>(CLSID_UnitTypeClass) &&
            add<UnitClass>(CLSID_UnitClass) && add<InfantryTypeClass>(CLSID_InfantryTypeClass) &&
            add<InfantryClass>(CLSID_InfantryClass) && add<BulletTypeClass>(CLSID_BulletTypeClass) &&
            add<WarheadTypeClass>(CLSID_WarheadTypeClass) && add<WeaponTypeClass>(CLSID_WeaponTypeClass));
    }

    bool field_types()
    {
        return add<BuildingTypeClass>(CLSID_BuildingTypeClass) &&
               add<BuildingClass>(CLSID_BuildingClass) &&
               add<FactoryClass>(CLSID_FactoryClass) &&
               add<OverlayTypeClass>(CLSID_OverlayTypeClass) &&
               add<TiberiumClass>(CLSID_TiberiumClass) &&
               add<TaskForceClass>(CLSID_TaskForceClass) &&
               add<ScriptTypeClass>(CLSID_ScriptTypeClass) && add<ScriptClass>(CLSID_ScriptClass) &&
               add<TeamTypeClass>(CLSID_TeamTypeClass) && add<TeamClass>(CLSID_TeamClass);
    }

    ~Factories()
    {
        for (auto id : cookies) CoRevokeClassObject(id);
    }
};

template<class List>
void destroy(List& list)
{
    while (list.Count()) delete list[list.Count()-1];
}

enum class Mode { single, duel, field };

bool empty_field()
{
    return !BuildingTypes.Count() && !Buildings.Count() && !::Factories.Count() &&
           !Tiberiums.Count() && !OverlayTypes.Count() && !Overlays.Count() &&
           !Teams.Count() && !TeamTypes.Count() && !Scripts.Count() &&
           !ScriptTypes.Count() && !TaskForces.Count();
}

struct World {
    Mode mode = Mode::single;
    const Battlefield* field = nullptr;
    const int old_seed = Seed;
    const Random2Class old_random = NonCriticalRandomNumber;
    const int old_frame = Frame;
    const int old_drawers = TileDrawers.Count();
    const unsigned old_count = FramesThisSecond;
    const GameType old_type = Session.Type;
    const bool windowed = WindowedMode;
    const bool own_video = !DirectDrawObject;
    const Cell last_event = LastRadarEventCell;
    std::array<GroundType, LAND_COUNT> terrain;
    const bool saved = ScenarioClass::WasGameSaved;
    const bool init_sounds = !Audio_Static_Sound_List.next;
    Factories factories;
    bool map_created = false;
    std::vector<std::pair<LandType, unsigned char>> ground;
    std::unique_ptr<RulesClass> rules;
    std::unique_ptr<ScenarioClass> scenario;
    std::unique_ptr<Types> types;
    std::unique_ptr<HouseClass> player, opponent;

    World() { std::copy_n(Ground, LAND_COUNT, terrain.begin()); }

    bool radar()
    {
        // Radar tracking is part of TechnoClass::AI, even when there is no
        // sidebar. Supply a blank background without requesting theater tiles.
        Map.Clear_Radar();
        Map.Init_Radar();
        Rect rect(0,0,40,20);
        auto size = Map.Compute_Background(rect, rect, false);
        Map.RadarSurface = new DSurface(size.Width, size.Height, true);
        return Map.RadarSurface->Bytes_Per_Pixel() == 2;
    }

    bool restore(IStream* stream)
    {
        if (Swizzler.Reset() != S_OK) return false;
        Scen->Load(stream);
        // Loading allocates temporary map cells and technos. Their constructors
        // must not advance IDs assigned to units produced after the checkpoint.
        const int next_id = Scen->UniqueID;
        if (Environment.Load(stream) != S_OK) return false;
        Rule->Load(stream);
        if (field) {
            CCINIClass defaults;
            BufferStraw input(settings,sizeof(settings)-1);
            if (!defaults.Load(input,false) || !Rule->Land_Types(defaults)) return false;
            land_types();
        }
        // Same order as Get_All. Skip the sidebar, theater and tile art.
        const bool loaded = Load_Vector(stream) == S_OK && Map.Load_State(stream) == S_OK &&
                            Load_Saved_Objects(stream);
        if (Swizzler.Reset() != S_OK || !loaded || Houses.Count()!=2 || PlayerPtr!=Houses[0] ||
            InfantryTypes.Count()!=1 || Weapons.Count()!=1 || Warheads.Count()!=1 ||
            BulletTypes.Count()!=1) return false;
        if (mode == Mode::field) {
            if (UnitTypes.Count()!=2 || BuildingTypes.Count()!=5 ||
                Tiberiums.Count()!=1 || OverlayTypes.Count()!=1) return false;
            int expected = Bullets.Count();
            for (int i=0; i<Technos.Count(); ++i) expected += !Technos[i]->IsInLimbo;
            if (Logic.Count()!=expected) return false;
        } else if (UnitTypes.Count()!=1 ||
                   Logic.Count()!=Units.Count()+Infantry.Count()+Bullets.Count()) return false;
        Scen->UniqueID = next_id;
        Search.Update_Map_Dimensions(Map.PlayRect);
        if (field && !install_ground()) return false;
        if (!radar()) return false;
        for (int i = 0; i < Technos.Count(); ++i) Technos[i]->IsRadarTracked = false;
        GameActive = true;
        return true;
    }

    void land_types()
    {
        // Maps without their theater use the same clear ground as the
        // built-in field. The construction test additionally needs its
        // Buildable flag. Respect explicit terrain rules when available.
        if (mode==Mode::field) Ground[LAND_CLEAR].Build=true;
        if (!field->known) return;
        CCFileClass file("RULESMD.INI");
        CCINIClass rules;
        if (file.Is_Available(0) && file.Size() < 32*1024*1024 && rules.Load(file,false)) {
            Rule->Land_Types(rules);
            if (mode==Mode::field)
                Ground[LAND_CLEAR].Build=rules.Get_Bool("Clear","Buildable",true);
        } else {
            for (auto ground : {LAND_ROAD, LAND_ROUGH, LAND_TIBERIUM, LAND_BEACH, LAND_ICE, LAND_RAILROAD})
                Ground[ground]=Ground[LAND_CLEAR];
        }
    }

    // A bare map records height but no ramp type. For the practice field
    // only, give the lower cell of a one-level step a slope so the original
    // Can_Reach can cross it. Taller drops still require actual terrain data.
    static RampType practice_ramp(const Cell& p)
    {
        struct Slope { int dx, dy; RampType ramp; };
        static constexpr Slope slopes[]={
            {1,0,RAMP_WEST}, {0,1,RAMP_NORTH}, {-1,0,RAMP_EAST}, {0,-1,RAMP_SOUTH},
            {1,1,RAMP_CORNER_NW}, {-1,1,RAMP_CORNER_NE},
            {-1,-1,RAMP_CORNER_SE}, {1,-1,RAMP_CORNER_SW}
        };
        for (auto s : slopes) {
            const Cell next(p.X+s.dx,p.Y+s.dy);
            if (next.X>=0 && next.X<MAP_CELL_W && next.Y>=0 && next.Y<MAP_CELL_H &&
                Map.Is_Valid(next) && Map[next].Height==Map[p].Height+1) return s.ramp;
        }
        return RAMP_NONE;
    }

    // Occupy_Down and Occupy_Up both recalculate the ground, including
    // during a single path search. Supply the same land and slope every
    // time without borrowing the renderer's transient global tile array.
    bool install_ground()
    {
        if (Map.CellZoneCount<=0 || field->terrain.size()!=field->map.tiles.size()) return false;
        ground.assign(Map.CellZoneCount,{LAND_CLEAR,RAMP_NONE});
        for (std::size_t i=0; i<field->map.tiles.size(); ++i) {
            const auto& p=field->map.tiles[i].pos;
            const Cell pos(p.x,p.y);
            const auto& info=field->terrain[i];
            if (!info && field->known) continue;
            if (info && (info->land<LAND_FIRST || info->land>=LAND_COUNT ||
                         info->ramp<RAMP_NONE || info->ramp>=RAMP_COUNT)) return false;
            auto& tile=ground[Map.Get_Cell_Zone_Index(pos)];
            tile.first=info ? static_cast<LandType>(info->land) : LAND_CLEAR;
            tile.second=info ? info->ramp : practice_ramp(pos);
        }
        Practice_Terrain=ground.data();
        return true;
    }

    bool setup_map(CCINIClass& defaults)
    {
        if (!field) {
            const Rect empty(0,0,0,0);
            Map.MapClass::Set_Map_Dimensions(defaults.Get_Rect("Map", "Size", empty), true, 0, false);
            Scen->Read_Waypoints(defaults);
            Map.RadarClass::Set_Local_Dimensions(defaults.Get_Rect("Map", "LocalSize", empty));
            Map.Fresh_Map();
        } else {
            const auto& map = field->map;
            if (map.starts.size() < (mode==Mode::field ? 1u : 2u) ||
                map.tiles.size() != field->terrain.size()) return false;
            const auto theater = Theater_From_Name(map.theater.c_str());
            if (theater != THEATER_NONE) Scen->Theater = theater;
            land_types();
            Map.MapClass::Set_Map_Dimensions(Rect(0,0,map.width,map.height), true, map.base, false);
            for (const auto& tile : map.tiles) Map[Cell(tile.pos.x,tile.pos.y)].Height = tile.height;
            for (unsigned i=0; i<map.starts.size(); ++i) {
                const auto pos = map.starts[i];
                Scen->Set_Waypoint(i,Cell(pos.x,pos.y));
            }
            Map.RadarClass::Set_Local_Dimensions(Rect(map.local_x,map.local_y,map.local_width,map.local_height));
            Map.Fresh_Map();
            if (!install_ground()) return false;
            Map.Reset_Iterator();
            while (auto* cell=Map.Iterate()) cell->Recalc_Attributes();
            if (field->known) Map.Compute_Zone_Connections();
        }
        Map.Zone_Reset();
        Map.Reset_All_Subzones();
        return true;
    }

    bool init(IStream* stream)
    {
        if (!factories.init(stream != nullptr)) return false;
        if (stream && mode==Mode::field && !factories.field_types()) return false;
        // Voc_Static_Save expects the sound list sentinel even in silent mode.
        if (init_sounds) ListInit(&Audio_Static_Sound_List);
        if (own_video) {
            WindowedMode = true;
            Prep_Direct_Draw();
            if (!DirectDrawObject || !Set_Video_Mode(MainWindow, 960, 640, 16)) return false;
        }
        Frame = 0;
        Session.Type = GAME_NORMAL;
        rules = std::make_unique<RulesClass>();
        Rule = rules.get();
        scenario = std::make_unique<ScenarioClass>();
        Scen = scenario.get();
        if (mode == Mode::duel) {
            Seed = 12345;
            Scen->RandomNumber = Seed;
            NonCriticalRandomNumber = Seed;
        }
        // Load_Saved_Objects may delete and replace TacticalMap.
        TacticalMap = new Tactical;
        map_created = true;
        Map.MapClass::One_Time();
        if (stream) return restore(stream);
        Scen->Campaign = static_cast<CampaignType>(1);
        Scen->Scenario = 42;
        Scen->Theater = THEATER_TEMPERATE;
        CCINIClass ini;
        BufferStraw input(settings, sizeof(settings) - 1);
        if (!ini.Load(input, false) || !Rule->Land_Types(ini) ||
            !Rule->Elevation_Model(ini) || !Rule->Radiation(ini)) return false;
        // HouseClass::AI indexes these lists by difficulty on every eighth tick.
        for (int i = 0; i < DIFF_COUNT; ++i) {
            Rule->TeamDelays.Add(30);
            Rule->AISlaveMinerNumber.Add(0);
            Rule->FillEarliestTeamProbability.Add(0);
            Rule->AIExtraRefineries.Add(0);
            Rule->AIForcePredictionFudge.Add(0);
        }
        if (!setup_map(ini)) return false;

        VeinholeMonsterClass::Init_Vein_Growth_System(true);
        if (!radar()) return false;
        types = std::make_unique<Types>();
        player = std::make_unique<HouseClass>(&types->player);
        opponent = std::make_unique<HouseClass>(&types->opponent);
        player->IsHuman = true;
        opponent->IsHuman = mode == Mode::duel;
        PlayerPtr = player.get();
        if (mode == Mode::field) {
            GameActive = true;
            return true;
        }
        auto* vehicle = new UnitClass(&types->vehicle, player.get());
        auto* infantry = new InfantryClass(&types->infantry, opponent.get());
        GameActive = true;
        ++ScenarioInit;
        bool placed = vehicle->Unlimbo(Scen->Get_Waypoint_Coord(0), DIR_E) &&
                      infantry->Unlimbo(Scen->Get_Waypoint_Coord(1), DIR_W);
        --ScenarioInit;
        return placed && Logic.Count() == 2;
    }

    ~World()
    {
        Practice_Terrain=nullptr;
        if (mode == Mode::field) {
            destroy(Teams);
            destroy(Scripts);
            destroy(::Factories);
        }
        if (GameActive || mode==Mode::field) {
            Process_Deferred_Deletion();
            while (Bullets.Count()) delete Bullets[0];
            while (Units.Count()) delete Units[0];
            while (Infantry.Count()) delete Infantry[0];
            if (mode==Mode::field) destroy(Buildings);
            Process_Deferred_Deletion();
            RadarEventClass::Clear();
            LastRadarEventCell = last_event;
            GameActive = false;
        }
        if (mode == Mode::field) {
            destroy(TeamTypes);
            destroy(ScriptTypes);
            destroy(TaskForces);
            destroy(BuildingTypes);
            destroy(Tiberiums);
            destroy(OverlayTypes);
        }
        PlayerPtr = nullptr;
        opponent.reset();
        player.reset();
        types.reset();
        // The loader constructs these objects individually through COM.
        destroy(Houses);
        destroy(HouseTypes);
        destroy(UnitTypes);
        destroy(InfantryTypes);
        destroy(Weapons);
        destroy(Warheads);
        destroy(BulletTypes);
        if (map_created) {
            VeinholeMonsterClass::Clear_Global_Data();
            Map.Clear_Radar();
            Map.Init_Radar();
            Map.Free_Cells();
            Map.Shutdown();
            Map.Array.Clear();
            while (TileDrawers.Count() > old_drawers) {
                const int index = TileDrawers.Count() - 1;
                delete TileDrawers[index];
                TileDrawers.Delete_Index(index);
            }
        }
        delete TacticalMap;
        TacticalMap = nullptr;
        scenario.reset();
        Scen = nullptr;
        rules.reset();
        Rule = nullptr;
        std::copy(terrain.begin(), terrain.end(), Ground);
        if (init_sounds) Audio_Static_Sound_List = {};
        ScenarioClass::WasGameSaved = saved;
        if (own_video) Reset_Video_Mode();
        WindowedMode = windowed;
        Frame = old_frame;
        Seed = old_seed;
        NonCriticalRandomNumber = old_random;
        FramesThisSecond = old_count;
        Session.Type = old_type;
    }
};

std::unique_ptr<World> world;

bool in_encounter() { return world && world->mode != Mode::field; }

void next_frame()
{
    ++Frame;
    Logic.AI();
    Process_Deferred_Deletion();
}

Position position(const ObjectClass& object)
{
    const auto c = object.Get_Coord();
    return {double(c.X)/CELL_LEPTON_W - 0.5, double(c.Y)/CELL_LEPTON_H - 0.5,
            double(c.Z)/LEVEL_LEPTON_H};
}

void read(Unit& unit, FootClass* object)
{
    if (!object) {
        unit.health = 0;
        unit.mission = "OUT";
        unit.moving = unit.targeting = false;
        return;
    }
    unit.position = position(*object);
    unit.x = object->Get_Cell().X;
    unit.y = object->Get_Cell().Y;
    unit.health = object->Strength;
    unit.maximum = object->Techno_Type_Class()->MaxStrength;
    unit.facing = unsigned(object->PrimaryFacing.Current().As_Dir32());
    unit.mission = MissionClass::Mission_Name(object->Get_Mission());
    unit.walked = object->TotalFramesWalked;
    unit.moving = object->Locomotion->Is_Moving();
    unit.targeting = object->TarCom != nullptr;
}

void snapshot(State& state)
{
    state.frame = Frame;
    read(state.vehicle, Units.Count() ? Units[0] : nullptr);
    read(state.infantry, Infantry.Count() ? Infantry[0] : nullptr);
    state.shots.clear();
    for (int i = 0; i < Bullets.Count(); ++i)
        state.shots.push_back(position(*Bullets[i]));
    // An in-flight projectile can still change the result after a unit dies.
    if (!Bullets.Count() && (!Units.Count() || !Infantry.Count()))
        state.result = Units.Count() ? Outcome::vehicle : Infantry.Count() ? Outcome::infantry : Outcome::draw;
}

bool issue(State& state, Side side, MissionType mission, TargetClass target = {}, TargetClass destination = {})
{
    if (!in_encounter() || !Units.Count() || !Infantry.Count()) return false;
    if (world->mode != Mode::duel && side != Side::vehicle) return false;
    FootClass* actor = side == Side::vehicle ? static_cast<FootClass*>(Units[0]) : Infantry[0];
    EventClass order(actor->House->HeapID, actor, mission, target, destination, TargetClass());
    order.Execute();
    snapshot(state);
    return true;
}

bool start(State& state, IStream* stream, Mode mode = Mode::single, const Battlefield* field = nullptr)
{
    if (mode==Mode::field && !empty_field()) return false;
    if (world || GameActive || Rule || Scen || PlayerPtr || TacticalMap || Map.Array.Length() ||
        HouseTypes.Count() || UnitTypes.Count() || InfantryTypes.Count() ||
        Weapons.Count() || Warheads.Count() || BulletTypes.Count() ||
        Logic.Count() || Houses.Count() || Units.Count() || Infantry.Count() || Bullets.Count() ||
        ObjectsToDelete.Count() || RadarEventClass::RadarEvents.Count() || Map.RadarSurface) return false;
    auto game = std::make_unique<World>();
    game->mode = mode;
    game->field = field;
    if (!game->init(stream)) return false;
    world = std::move(game);
    state = State{};
    state.vehicle.maximum = UnitTypes[0]->MaxStrength;
    state.infantry.maximum = InfantryTypes[0]->MaxStrength;
    Map.Reset_Iterator();
    while (auto* tile = Map.Iterate()) {
        const auto pos = tile->Fetch_CellID();
        state.cells.push_back({pos.X, pos.Y, Map.In_Local_Radar(pos, false), int(tile->Height),
                               tile->Land == LAND_WATER, tile->Land == LAND_ROCK || tile->Land == LAND_WALL});
    }
    if (mode != Mode::field) snapshot(state);
    return true;
}

} // namespace

std::uint64_t terrain_id(const Battlefield& field)
{
    // FNV-style integer folding. Only used to identify different game data,
    // never to authenticate data. Do not hash object padding or pointers.
    std::uint64_t result=14695981039346656037ULL;
    auto add=[&](int v) {
        result^=std::uint32_t(v);
        result*=1099511628211ULL;
    };
    const auto& map=field.map;
    for (auto ch : map.theater) add(ch);
    for (auto v : {map.width,map.height,map.base,map.local_x,map.local_y,map.local_width,
                   map.local_height,int(map.starts.size())}) add(v);
    for (auto p : map.starts) { add(p.x); add(p.y); }
    add(int(map.tiles.size()));
    for (const auto& tile : map.tiles) {
        for (auto v : {tile.pos.x,tile.pos.y,tile.height,tile.tile,tile.subtile,
                       tile.overlay,tile.overlay_data,int(tile.local)}) add(v);
    }
    // Distinguish practice ground with inferred slopes from older flat-cell
    // saves, even though both can have the same tile IDs and no TMP files.
    if (!field.known) add(1);
    add(int(field.terrain.size()));
    for (const auto& t : field.terrain) {
        add(bool(t));
        if (t) for (auto v : {t->land,t->ramp,t->height,t->resolved_id,t->subtile}) add(v);
    }
    return result ? result : 1;
}

bool open(State& state, const Battlefield* field) { return start(state, nullptr, Mode::single, field); }
bool open_duel(State& state, const Battlefield* field) { return start(state, nullptr, Mode::duel, field); }
bool open_saved(State& state, IStream* stream) { return stream && start(state, stream); }
void close() { if (in_encounter()) world.reset(); }

bool open_field(std::vector<Tile>& cells, const Battlefield* field)
{
    State state;
    if (!start(state, nullptr, Mode::field, field)) return false;
    cells = std::move(state.cells);
    return true;
}

bool step_field()
{
    if (!world || world->mode != Mode::field) return false;
    next_frame();
    return true;
}

void close_field()
{
    if (world && world->mode == Mode::field) world.reset();
}

bool FieldCheckpoint::save()
{
    IStreamPtr next;
    if (!world || world->mode!=Mode::field ||
        storage::memory_stream(&next)!=S_OK || !Put_All(next,0)) return false;
    saved_frame = Frame;
    content = next;
    return true;
}

bool FieldCheckpoint::load(std::vector<Tile>& cells, const Battlefield* field) const
{
    if (world || !content || content->Seek({}, STREAM_SEEK_SET, nullptr)!=S_OK) return false;
    State state;
    if (!start(state,content,Mode::field,field)) return false;
    if (Frame!=saved_frame) {
        close_field();
        return false;
    }
    cells = std::move(state.cells);
    return true;
}

bool Checkpoint::save(const State& state)
{
    IStreamPtr next;
    if (!in_encounter() || storage::memory_stream(&next) != S_OK || !Put_All(next, 0)) return false;
    content = next;
    saved_frame = Frame;
    vehicle = state.vehicle;
    infantry = state.infantry;
    return true;
}

bool Checkpoint::load(State& state) const
{
    if (!in_encounter() || !content || content->Seek({}, STREAM_SEEK_SET, nullptr) != S_OK) return false;
    const auto mode = world->mode;
    const auto* field = world->field;
    close();
    if (!start(state, content, mode, field)) return false;
    // There is no live object in the engine for a defeated unit's last tile.
    if (!state.vehicle.health) state.vehicle = vehicle;
    if (!state.infantry.health) state.infantry = infantry;
    return state.frame == saved_frame;
}

bool reset(State& state)
{
    if (!in_encounter()) return false;
    const auto mode = world->mode;
    const auto* field = world->field;
    close();
    return start(state, nullptr, mode, field);
}

bool move(State& state, int x, int y) { return move(state, Side::vehicle, x, y); }
bool attack(State& state) { return attack(state, Side::vehicle); }
bool stop(State& state) { return stop(state, Side::vehicle); }

bool move(State& state, Side side, int x, int y)
{
    if (!world || x < 0 || y < 0 || x >= MAP_CELL_W || y >= MAP_CELL_H) return false;
    const Cell point(x, y);
    if (!Map.Is_Valid(point) || !Map.In_Local_Radar(point, false) ||
        (side == Side::vehicle && Infantry.Count() && Infantry[0]->Get_Cell() == point) ||
        (side == Side::infantry && Units.Count() && Units[0]->Get_Cell() == point)) return false;
    return issue(state, side, MISSION_MOVE, {}, TargetClass(point));
}

bool attack(State& state, Side side)
{
    if (!world || !Units.Count() || !Infantry.Count()) return false;
    const auto target = side == Side::vehicle ? TargetClass(Infantry[0]) : TargetClass(Units[0]);
    return issue(state, side, MISSION_ATTACK, target);
}

bool stop(State& state, Side side)
{
    return issue(state, side, MISSION_STOP);
}

bool step(State& state)
{
    if (!in_encounter() || state.result != Outcome::running) return false;
    next_frame();
    snapshot(state);
    return true;
}
} // namespace ra2::simulation::encounter
