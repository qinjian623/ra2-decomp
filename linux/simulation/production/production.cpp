// SPDX-License-Identifier: GPL-3.0-or-later
#include "skirmish.h"
#include "layout.h"
#include "game_save.h"
#include <memory>

#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "building.h"
#include "builtype.h"
#include "bullet.h"
#include "cell.h"
#include "event.h"
#include "factory.h"
#include "house.h"
#include "houstype.h"
#include "infantry.h"
#include "infatype.h"
#include "ilocos.h"
#include "isun.h"
#include "overtype.h"
#include "rules.h"
#include "tiberium.h"
#include "scheme.h"
#include "tracker.h"
#include "unit.h"
#include "unittype.h"

void __fastcall Group_Assign(int group);
int __fastcall FUN_00730A10(int group);

namespace ra2::simulation::production {
namespace {
constexpr Item products[] = {Item::barracks, Item::workshop, Item::infantry, Item::vehicle,
                             Item::refinery, Item::power};

bool building(Item item)
{
    return item == Item::barracks || item == Item::workshop ||
           item == Item::refinery || item == Item::power;
}

void configure(TechnoTypeClass& type, int cost)
{
    type.Level = 1;
    type.Cost = cost;
    type.Ownable = 1;
}

void foundation(BuildingTypeClass& type, std::vector<Cell>& footprint)
{
    // ArtINI normally supplies the foundation. These test buildings occupy
    // each cell of a rectangle, terminated by the engine's end marker.
    for (int y=0; y<type.Height(); ++y)
        for (int x=0; x<type.Width(); ++x) footprint.emplace_back(x,y);
    footprint.push_back(REFRESH_EOL);
    type.OccupyList = footprint.data();
}

void configure(BuildingTypeClass& type, int cost, RTTIType output, BSizeType size,
               std::vector<Cell>& footprint)
{
    configure(type,cost);
    type.ToBuild = output;
    type.Size = size;
    type.ExitList = type.Exit_List();
    foundation(type,footprint);
    type.MaxStrength = 400;
    type.BuildLimit = 1;
    type.IsCrew = false;
    type.IsRepairable = true;
    type.ClickRepairable = true;
    auto& stages = type.Anims[BSTATE_CONSTRUCTION];
    stages.Count = 4;
    stages.Rate = 2;
    type.BuildCat = 4; // Infrastructure
}

// Neutral test types. The original building AI uses a house remap even when
// there are no image frames, so install a default scheme for the field.
struct Base {
    const encounter::Battlefield* field;
    Layout layout;
    ColorScheme scheme;
    std::array<std::vector<Cell>,5> footprints;
    OverlayTypeClass& pile;
    TiberiumClass& ore;
    UnitTypeClass& miner;
    std::vector<Cell> deposits;
    BuildingTypeClass &yard, &barracks, &workshop, &refinery, &station;
    std::unique_ptr<Opponent> opponent;

    Base(bool restore, const encounter::Battlefield* field, const Layout& layout)
        : field(field), layout(layout), pile(field_type(restore,OverlayTypes,0,"TestOrePile")),
          ore(field_type(restore,Tiberiums,0,"TestOre")),
          miner(field_type(restore,UnitTypes,1,"TestMiner")),
          yard(field_type(restore,BuildingTypes,0,"TestYard")),
          barracks(field_type(restore,BuildingTypes,1,"TestBarracks")),
          workshop(field_type(restore,BuildingTypes,2,"TestWorkshop")),
          refinery(field_type(restore,BuildingTypes,3,"TestRefinery")),
          station(field_type(restore,BuildingTypes,4,"TestGenerator"))
    {
        PlayerPtr->Scheme = ColorSchemes.ID(&scheme);
        if (!restore) return;
        for (int i=0; i<BuildingTypes.Count(); ++i) foundation(*BuildingTypes[i],footprints[i]);
        resources(true);
    }

    void resources(bool restore=false)
    {
        // This small patch of ore is finite. Set both growth percentages
        // to zero, leaving harvesting and unloading to the unit AI.
        pile.IsTiberium = true;
        pile.Land = LAND_TIBERIUM;
        ore.Overlay = &pile;
        ore.Variety = 1;
        ore.FrameCount = 12;
        ore.CreditValue = 40;
        ore.SpreadPercentage = ore.GrowthPercentage = 0;
        Ground[LAND_TIBERIUM] = Ground[LAND_CLEAR];
        Ground[LAND_TIBERIUM].Build = false;
        for (auto point : layout.ore) {
            const Cell pos(point.x,point.y);
            deposits.push_back(pos);
            if (restore) continue;
            auto& cell = Map[pos];
            cell.Overlay = pile.HeapID;
            cell.OverlayData = 8;
            cell.IsVisible = cell.IsMapped = true;
            // The miner's Tiberium_Check asks Is_Shrouded about the shroud
            // plane below the raised cell. Reveal that projected cell too.
            if (field && cell.Height>=2) {
                int shift=cell.Height/2;
                const Cell projected(pos.X-shift,pos.Y-shift);
                if (projected.X>=0 && projected.Y>=0 && Map.Is_Valid(projected)) {
                    auto& visible=Map[projected];
                    visible.IsVisible=visible.IsMapped=true;
                }
            }
            cell.Recalc_Attributes();
        }
        TiberiumClass::Init_Tiberium_Spread_System();
        TiberiumClass::Init_Tiberium_Growth_System();
        if (restore) return;

        Rule->HarvesterLoadRate = 1;
        Rule->HarvesterDumpRate = 0.003;
        Rule->HarvesterTooFarDistance = 30;
        configure(miner,120);
        miner.Locomotor = CLSID_DriveLocomotion;
        miner.ROT = 8;
        miner.MaxSpeed = MPH_MEDIUM;
        miner.Speed = SPEED_TRACK;
        miner.MaxStrength = 250;
        miner.Harvester = miner.ResourceGatherer = true;
        miner.Capacity = 4;
        miner.Dock.Add(&refinery);
        Rule->HarvesterUnit.Add(&miner);
        refinery.IsRefinery = refinery.IsDockUnload = true;
        refinery.Capacity = 100;
        refinery.FreeUnit = &miner;
    }

    bool init(bool battle)
    {
        // In GAME_NORMAL the original group commands check IsPlayerControl.
        PlayerPtr->IsPlayerControl = true;
        PlayerPtr->Control.TechLevel = 10;
        PlayerPtr->Credits = 1200;
        configure(yard,400,RTTI_BUILDINGTYPE,BSIZE_22,footprints[0]);
        yard.ProduceCashAmount = 120;
        yard.ProduceCashDelay = 180;
        yard.IsUnsellable = true;
        yard.Power = 100;
        Rule->BuildConst.Add(&yard);
        Rule->RepairRate = 0.008;
        Rule->RepairStep = 20;
        Rule->RepairPercent = 0.5;
        configure(barracks,160,RTTI_INFANTRYTYPE,BSIZE_22,footprints[1]);
        configure(workshop,240,RTTI_UNITTYPE,BSIZE_53,footprints[2]);
        configure(refinery,320,RTTI_NONE,BSIZE_33,footprints[3]);
        configure(station,160,RTTI_NONE,BSIZE_22,footprints[4]);
        barracks.Drain = 25;
        workshop.Drain = 45;
        refinery.Drain = 60;
        station.Power = 100;
        resources();
        workshop.IsWeaponsFactory = true;
        workshop.DoorStages = 8;
        workshop.DeployTime = 0.005;
        auto* troop = InfantryTypes[0];
        auto* vehicle = UnitTypes[0];
        configure(*troop,100);
        configure(*vehicle,200);
        troop->Prerequisite.Add(barracks.HeapID);
        vehicle->Prerequisite.Add(workshop.HeapID);
        auto* start = new BuildingClass(&yard,PlayerPtr);
        ++ScenarioInit;
        const bool placed = start->Unlimbo(Coord(Cell(layout.home.x,layout.home.y)),DIR_N);
        --ScenarioInit;
        if (placed) {
            start->Revealed(PlayerPtr);
            start->Grand_Opening();
            // A damaged starting yard gives the repair order a visible effect.
            start->HealthRatio = 0.8;
            PlayerPtr->Recalc_Power_Drain();
        }
        if (!placed || !battle) return placed;
        opponent = std::make_unique<Opponent>(yard,barracks,workshop);
        return opponent->init(layout);
    }

    ~Base()
    {
        opponent.reset();
        // A factory owns its unfinished object until Abandon or Completed.
        // Abort the whole queue before deleting the structures it uses.
        for (auto item : products) {
            if (current(item)) send(item,EventClass::ABANDON_ALL);
        }
        Process_Deferred_Deletion();
        // Unit destructors recheck their building prerequisites.
        while (Bullets.Count()) delete Bullets[Bullets.Count()-1];
        while (Units.Count()) delete Units[Units.Count()-1];
        while (Infantry.Count()) delete Infantry[Infantry.Count()-1];
        while (Buildings.Count()) delete Buildings[Buildings.Count()-1];
        Rule->HarvesterUnit.Clear();
        for (auto pos : deposits) {
            Map[pos].Overlay = OVERLAY_NONE;
            Map[pos].OverlayData = 0;
        }
        Process_Deferred_Deletion();
    }

    TechnoTypeClass* type(Item item)
    {
        switch (item) {
        case Item::barracks: return &barracks;
        case Item::workshop: return &workshop;
        case Item::infantry: return InfantryTypes[0];
        case Item::vehicle: return UnitTypes[0];
        case Item::refinery: return &refinery;
        case Item::power: return &station;
        default: return nullptr;
        }
    }

    FactoryClass* current(Item item)
    {
        auto* factory = building(item) ? PlayerPtr->BuildingFactory :
                        item == Item::infantry ? PlayerPtr->InfantryFactory :
                        item == Item::vehicle ? PlayerPtr->UnitFactory : nullptr;
        return factory && factory->Is_Currently_Producing(type(item)) ? factory : nullptr;
    }

    bool available(Item item)
    {
        auto* product = type(item);
        return product && (!building(item) || !PlayerPtr->BuildingFactory) &&
               PlayerPtr->Can_Build(product,false,true)>0 &&
               product->Who_Can_Build_Me(false,true,true,PlayerPtr);
    }

    void send(Item item, EventClass::EventType event)
    {
        auto* product = type(item);
        EventClass(PlayerPtr->HeapID,event,product->Fetch_RTTI(),
                   product->Fetch_Heap_ID(),FALSE).Execute();
    }

    BuildingTypeClass* ready()
    {
        auto* factory = PlayerPtr->BuildingFactory;
        if (!factory || !factory->Has_Completed()) return nullptr;
        return static_cast<BuildingClass*>(factory->Get_Object())->Class;
    }

    Item kind(const BuildingTypeClass* type) const
    {
        if (type==&yard) return Item::yard;
        if (type==&barracks) return Item::barracks;
        if (type==&workshop) return Item::workshop;
        if (type==&refinery) return Item::refinery;
        return Item::power;
    }

    BuildingClass* site(Item item) const
    {
        for (int i=0; i<Buildings.Count(); ++i) {
            auto* b = Buildings[i];
            if (b->House==PlayerPtr && !b->IsInLimbo && kind(b->Class)==item) return b;
        }
        return nullptr;
    }

    void snapshot(State& state)
    {
        state.frame = Frame;
        state.map_id = layout.map_id;
        state.two_bases = layout.two_bases;
        state.result = opponent ? opponent->result : Outcome::training;
        state.squads = opponent ? opponent->squads : 0;
        state.credits = PlayerPtr->Available_Money();
        state.supply = PlayerPtr->Power;
        state.drain = PlayerPtr->Drain;
        state.ore = state.cargo = 0;
        state.deposits.clear();
        for (auto p : deposits) {
            if (Map[p].Tiberium_Type_Here()!=ore.HeapID) continue;
            const int remaining = Map[p].OverlayData;
            state.ore += remaining;
            state.deposits.push_back({p.X,p.Y,remaining});
        }
        state.ready = ready() ? kind(ready()) : Item::none;
        for (auto item : products) {
            auto& offer = state.offers[int(item)];
            auto* product = type(item);
            offer = {};
            offer.cost = product->Cost_Of(PlayerPtr);
            if (building(item)) {
                auto* type = static_cast<BuildingTypeClass*>(product);
                offer.width = type->Width();
                offer.height = type->Height();
            }
            if (auto* factory = current(item)) {
                offer.count = factory->Total(product);
                offer.percent = 100 * factory->Completion() / FactoryClass::STEP_COUNT;
                offer.phase = factory->Has_Completed() ? Phase::ready :
                              factory->Is_Suspended() ? Phase::paused :
                              factory->Is_On_Hold() ? Phase::funds : Phase::working;
            } else if (available(item)) {
                offer.phase = Phase::available;
            }
        }
        state.actors.clear();
        for (int i=0; i<Buildings.Count(); ++i) {
            auto* object = Buildings[i];
            if (object->IsInLimbo) continue;
            auto* type = object->Class;
            const auto cell = object->Get_Cell();
            auto item = kind(type);
            if (item != Item::yard && object->House==PlayerPtr)
                state.offers[int(item)].phase = Phase::placed;
            state.actors.push_back({item,i,double(cell.X),double(cell.Y),
                                   type->Width(),type->Height(),false,
                                   object->Strength,type->MaxStrength,object->IsRepairing,
                                   object->Get_Mission()==MISSION_DECONSTRUCTION,0,
                                   object->Fetch_ID(),object->House!=PlayerPtr});
            state.actors.back().altitude=Map[cell].Height;
        }
        auto add = [&](FootClass* unit, Item item, int i) {
            if (unit->IsInLimbo) return;
            auto c = unit->Get_Coord();
            state.actors.push_back({item,i,double(c.X)/CELL_LEPTON_W - 0.5,
                                   double(c.Y)/CELL_LEPTON_H - 0.5,
                                   1,1,bool(unit->Locomotion->Is_Moving()),unit->Strength,
                                   unit->Techno_Type_Class()->MaxStrength,false,false,0,
                                   unit->Fetch_ID(),unit->House!=PlayerPtr,unit->TarCom!=nullptr,
                                   MissionClass::Mission_Name(unit->Get_Mission())});
            state.actors.back().altitude=double(c.Z)/LEVEL_LEPTON_H;
            if (unit->House==PlayerPtr && unit->Group>=0 && unit->Group<group_count)
                state.actors.back().group = unit->Group+1;
            if (item==Item::harvester) {
                state.actors.back().cargo = int(unit->Storage.Get_Total_Amount());
                state.cargo += state.actors.back().cargo;
            }
        };
        for (int i=0; i<Infantry.Count(); ++i) add(Infantry[i],Item::infantry,i);
        for (int i=0; i<Units.Count(); ++i)
            add(Units[i],Units[i]->Class==&miner ? Item::harvester : Item::vehicle,i);
        state.shots.clear();
        for (int i=0; i<Bullets.Count(); ++i) {
            const auto c = Bullets[i]->Get_Coord();
            state.shots.push_back({double(c.X)/CELL_LEPTON_W-0.5,
                                   double(c.Y)/CELL_LEPTON_H-0.5,double(c.Z)/LEVEL_LEPTON_H});
        }
    }
};

std::unique_ptr<Base> base;

bool active()
{
    return base && (!base->opponent || base->opponent->result==Outcome::running);
}

bool valid(int x, int y)
{
    if (x<0 || y<0 || x>=MAP_CELL_W || y>=MAP_CELL_H) return false;
    const Cell cell(x,y);
    return Map.Is_Valid(cell) && Map.In_Local_Radar(cell,false);
}
} // namespace

bool open(State& state, bool battle, const encounter::Battlefield* field)
{
    if (base || !encounter::open_field(state.cells,field)) return false;
    Layout layout;
    if (field && (!plan(layout,*field) || (battle && !layout.two_bases))) {
        encounter::close_field();
        return false;
    }
    base = std::make_unique<Base>(false,field,layout);
    if (!base->init(battle)) {
        close();
        return false;
    }
    base->snapshot(state);
    return true;
}

void close()
{
    if (!base) return;
    base.reset();
    encounter::close_field();
}

bool reset(State& state)
{
    if (!base) return false;
    const bool battle = bool(base->opponent);
    const auto* field=base->field;
    close();
    return open(state,battle,field);
}

bool Checkpoint::save()
{
    if (!active() || !field.save()) return false;
    battle = bool(base->opponent);
    map_id = base->layout.map_id;
    if (battle) {
        squads = base->opponent->squads;
        next_infantry = base->opponent->next_infantry;
        next_vehicle = base->opponent->next_vehicle;
    }
    return true;
}

bool Checkpoint::load(State& state) const
{
    if (!base || frame()<0 || bool(base->opponent)!=battle || map_id!=base->layout.map_id) return false;
    const auto* map=base->field;
    const auto layout=base->layout;
    close();
    if (!field.load(state.cells,map)) return false;
    if (TeamTypes.Count()!=(battle ? 2 : 0) || TaskForces.Count()!=(battle ? 2 : 0) ||
        ScriptTypes.Count()!=(battle ? 1 : 0)) {
        encounter::close_field();
        return false;
    }
    base = std::make_unique<Base>(true,map,layout);
    if (battle) {
        Houses[1]->Scheme = PlayerPtr->Scheme;
        base->opponent = std::make_unique<Opponent>(base->yard,base->barracks,base->workshop,true);
        base->opponent->squads = squads;
        base->opponent->next_infantry = next_infantry;
        base->opponent->next_vehicle = next_vehicle;
    }
    base->snapshot(state);
    return true;
}

bool order(State& state, Item item)
{
    if (!active() || !base->type(item)) return false;
    auto* factory = base->current(item);
    if (!factory && !base->available(item)) return false;
    if (factory && (factory->Has_Completed() || (building(item) && !factory->Is_Suspended())))
        return false;
    const int before = factory ? factory->Total(base->type(item)) : 0;
    const bool resume = factory && factory->Is_Suspended();
    base->send(item,EventClass::PRODUCE);
    base->snapshot(state);
    const auto& after = state.offers[int(item)];
    return resume ? after.phase != Phase::paused : after.count > before;
}

bool suspend(State& state, Item item)
{
    if (!active()) return false;
    auto* factory = base->current(item);
    if (!factory || !factory->Is_Building()) return false;
    base->send(item,EventClass::SUSPEND);
    base->snapshot(state);
    return state.offers[int(item)].phase == Phase::paused;
}

bool cancel(State& state, Item item)
{
    if (!active()) return false;
    auto* factory = base->current(item);
    if (!factory) return false;
    int before = factory->Total(base->type(item));
    base->send(item,EventClass::ABANDON);
    base->snapshot(state);
    return state.offers[int(item)].count < before;
}

bool legal_site(BuildingTypeClass& type, HouseClass& owner, int x, int y)
{
    if (!valid(x,y)) return false;
    if (base->field && !flat_site(x,y,type.Width(),type.Height(),type.IsRefinery || type.IsWeaponsFactory))
        return false;
    for (int i=0; i<type.Width(); ++i)
        for (int j=0; j<type.Height(); ++j)
            if (!valid(x+i,y+j)) return false;
    if (type.IsRefinery || type.IsWeaponsFactory) {
        const int exit = x+type.Width();
        if (!valid(exit,y+1) || Map[Cell(exit,y+1)].Cell_Building()) return false;
    }
    const Cell pos(x,y);
    return type.Legal_Placement(pos,&owner) &&
           Map.Passes_Proximity_Check(&type,owner.HeapID,type.Occupy_List(true),pos);
}

bool can_place(int x, int y)
{
    auto* type = active() ? base->ready() : nullptr;
    return type && legal_site(*type,*PlayerPtr,x,y);
}

bool place(State& state, int x, int y)
{
    if (!can_place(x,y)) return false;
    const Item item = base->kind(base->ready());
    EventClass(PlayerPtr->HeapID,EventClass::PLACE,RTTI_BUILDING,
               base->ready()->Fetch_Heap_ID(),FALSE,Cell(x,y)).Execute();
    // The generated construction stages stand in for the missing buildup art.
    if (auto* built = base->site(item)) built->HasBuildupData = true;
    base->snapshot(state);
    return !PlayerPtr->BuildingFactory;
}

bool move(State& state, Item item, int index, int x, int y)
{
    if (!active() || index<0 || !valid(x,y) || Map[Cell(x,y)].Cell_Building()) return false;
    FootClass* actor = nullptr;
    if (item==Item::infantry && index<Infantry.Count()) actor = Infantry[index];
    if ((item==Item::vehicle || item==Item::harvester) && index<Units.Count() &&
        (Units[index]->Class==&base->miner)==(item==Item::harvester)) actor = Units[index];
    if (!actor || actor->House!=PlayerPtr || actor->IsInLimbo || actor->IsTethered) return false;
    EventClass(PlayerPtr->HeapID,actor,MISSION_MOVE,{},TargetClass(Cell(x,y)),TargetClass()).Execute();
    base->snapshot(state);
    return true;
}

namespace {
TechnoClass* lookup(int id)
{
    for (int i=0; i<Technos.Count(); ++i) {
        auto* object = Technos[i];
        if (object->Fetch_ID()==id && !object->IsInLimbo && object->Strength>0) return object;
    }
    return nullptr;
}

bool issue(State& state, int id, MissionType mission, int target_id = -1)
{
    if (!active()) return false;
    auto* unit = lookup(id);
    if (!unit || !unit->Is_Foot() || unit->House!=PlayerPtr || unit->IsTethered ||
        unit->Techno_Type_Class()==&base->miner) return false;
    TargetClass target;
    if (mission==MISSION_ATTACK) {
        auto* enemy = lookup(target_id);
        if (!enemy || enemy->House==PlayerPtr) return false;
        target = TargetClass(enemy);
    } else if (mission==MISSION_GUARD_AREA) {
        target = TargetClass(unit->Get_Cell());
    }
    EventClass(PlayerPtr->HeapID,unit,mission,target,TargetClass(),TargetClass()).Execute();
    base->snapshot(state);
    return true;
}
} // namespace

bool attack(State& state, int id, int target) { return issue(state,id,MISSION_ATTACK,target); }
bool guard(State& state, int id) { return issue(state,id,MISSION_GUARD_AREA); }
bool stop(State& state, int id) { return issue(state,id,MISSION_STOP); }

bool assign_group(State& state, int group, const std::vector<int>& members)
{
    if (!active() || group<1 || group>group_count || members.empty() || CurrentObject.Count())
        return false;

    // Let the original command replace the previous group and remove each
    // member from its old one. Object selection is temporary, just for the
    // command. The window tracks live selections by id across frames.
    std::vector<TechnoClass*> units;
    for (int id : members) {
        auto* unit = lookup(id);
        if (!unit || unit->House!=PlayerPtr || !unit->Is_Foot() || !unit->ObjectClass::Select()) break;
        units.push_back(unit);
    }
    const bool ready = units.size()==members.size();
    if (ready) Group_Assign(group);
    for (auto* unit : units) unit->ObjectClass::Unselect();
    if (!ready) return false;
    base->snapshot(state);
    return FUN_00730A10(group)==int(members.size());
}

bool harvest(State& state)
{
    if (!active() || !base->site(Item::refinery)) return false;
    bool ordered = false;
    for (int i=0; i<Units.Count(); ++i) {
        auto* u = Units[i];
        if (u->House!=PlayerPtr || u->Class!=&base->miner || u->IsInLimbo || u->IsTethered) continue;
        EventClass(PlayerPtr->HeapID,u,MISSION_HARVEST,{},TargetClass(),TargetClass()).Execute();
        ordered = true;
    }
    base->snapshot(state);
    return ordered;
}

bool repair(State& state, Item item)
{
    auto* b = active() ? base->site(item) : nullptr;
    if (!b || !b->Can_Repair() || b->Get_Mission()==MISSION_DECONSTRUCTION) return false;
    EventClass(PlayerPtr->HeapID,EventClass::REPAIR,TargetClass(b)).Execute();
    base->snapshot(state);
    return true;
}

bool sell(State& state, Item item)
{
    auto* b = active() ? base->site(item) : nullptr;
    if (!b || !b->Can_Demolish()) return false;
    EventClass(PlayerPtr->HeapID,EventClass::SELL,TargetClass(b)).Execute();
    base->snapshot(state);
    return b->Get_Mission()==MISSION_DECONSTRUCTION;
}

void release_unit(HouseClass& owner, FactoryClass* factory)
{
    if (!factory || !factory->Has_Completed()) return;
    auto* unit = factory->Get_Object();
    auto* source = unit->Who_Can_Build_Me(false,true);
    if (!source || source->Get_Mission()==MISSION_UNLOAD) return;
    // A type id of -1 advances the queue after the current unit leaves.
    EventClass(owner.HeapID,EventClass::PLACE,unit->Fetch_RTTI(),-1,FALSE,CELL_NONE).Execute();
}

bool step(State& state)
{
    if (!active() || !encounter::step_field()) return false;
    release_unit(*PlayerPtr,PlayerPtr->InfantryFactory);
    release_unit(*PlayerPtr,PlayerPtr->UnitFactory);
    if (base->opponent) base->opponent->tick(base->field!=nullptr);
    base->snapshot(state);
    return true;
}
} // namespace ra2::simulation::production
