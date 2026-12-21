// SPDX-License-Identifier: GPL-3.0-or-later
#include "skirmish.h"
#include "layout.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_script.h"
#include "building.h"
#include "builtype.h"
#include "event.h"
#include "factory.h"
#include "house.h"
#include "infantry.h"
#include "infatype.h"
#include "scenario.h"
#include "script.h"
#include "taskforc.h"
#include "team.h"
#include "teamtype.h"
#include "unit.h"
#include "unittype.h"

namespace ra2::simulation::production {
namespace {
BuildingClass* find(HouseClass& owner, const BuildingTypeClass& type)
{
    for (int i=0; i<owner.Buildings.Count(); ++i) {
        auto* b = owner.Buildings[i];
        if (b->Class==&type && !b->IsInLimbo && b->Strength>0) return b;
    }
    return nullptr;
}

// TeamClass owns its membership, but ScriptClass objects are in a separate
// scenario list. Retire each script after its last team disbands.
void retire_scripts()
{
    for (int i=Scripts.Count()-1; i>=0; --i) {
        bool active = false;
        for (int j=0; j<Teams.Count(); ++j) active |= Teams[j]->Script==Scripts[i];
        if (!active) delete Scripts[i];
    }
}
} // namespace

struct Opponent::Orders {
    HouseClass& owner = *Houses[1];
    BuildingTypeClass &yard, &barracks, &workshop;
    ScriptTypeClass& script;
    TaskForceClass &patrol, &armor;
    TeamTypeClass &infantry, &vehicles;

    Orders(BuildingTypeClass& y, BuildingTypeClass& b, BuildingTypeClass& w, bool restore)
        : yard(y), barracks(b), workshop(w),
          script(field_type(restore,ScriptTypes,0,"TestOrders")),
          patrol(field_type(restore,TaskForces,0,"TestPatrol")),
          armor(field_type(restore,TaskForces,1,"TestArmor")),
          infantry(field_type(restore,TeamTypes,0,"TestTroop")),
          vehicles(field_type(restore,TeamTypes,1,"TestColumn"))
    {
        if (restore) return;
        script.MissionCount = 1;
        script.MissionList[0] = TeamMissionClass(TMISSION_ATT_WAYPT,2);
        auto setup = [&](TeamTypeClass& team, TaskForceClass& group, TechnoTypeClass* unit) {
            group.ClassCount = 1;
            group.Members[0] = EnlistedMemberClass(1,unit);
            team.TaskForce = &group;
            team.Script = &script;
            team.House = &owner;
        };
        setup(infantry,patrol,InfantryTypes[0]);
        setup(vehicles,armor,UnitTypes[0]);
    }

    ~Orders()
    {
        while (Teams.Count()) delete Teams[Teams.Count()-1];
        retire_scripts();
        for (auto* f : {owner.BuildingFactory,owner.InfantryFactory,owner.UnitFactory}) {
            if (!f || !f->Get_Object()) continue;
            auto* type = f->Get_Object()->Techno_Type_Class();
            EventClass(owner.HeapID,EventClass::ABANDON_ALL,type->Fetch_RTTI(),
                       type->Fetch_Heap_ID(),FALSE).Execute();
        }
    }

    void produce(TechnoTypeClass& type)
    {
        if (owner.Available_Money()<type.Cost_Of(&owner) || owner.Can_Build(&type,false,true)<=0 ||
            !type.Who_Can_Build_Me(false,true,true,&owner)) return;
        EventClass(owner.HeapID,EventClass::PRODUCE,type.Fetch_RTTI(),type.Fetch_Heap_ID(),FALSE).Execute();
    }

    void expand()
    {
        if (!owner.BuildingFactory) {
            if (!find(owner,barracks)) produce(barracks);
            else if (!find(owner,workshop)) produce(workshop);
            return;
        }
        if (!owner.BuildingFactory->Has_Completed()) return;
        auto* type = static_cast<BuildingClass*>(owner.BuildingFactory->Get_Object())->Class;
        auto* base=find(owner,yard);
        if (!base) return;
        const Cell preferred = base->Get_Cell() + (type==&barracks ? Cell(-3,1) : Cell(-1,3));
        // Troops can occupy the preferred foundation. Search nearby using the
        // same footprint, proximity and exit checks as the player's cursor.
        for (int radius=0; radius<=5; ++radius) {
            for (int y=preferred.Y-radius; y<=preferred.Y+radius; ++y) {
                for (int x=preferred.X-radius; x<=preferred.X+radius; ++x) {
                    if (!legal_site(*type,owner,x,y)) continue;
                    EventClass(owner.HeapID,EventClass::PLACE,RTTI_BUILDING,
                               type->HeapID,FALSE,Cell(x,y)).Execute();
                    if (auto* built=find(owner,*type)) built->HasBuildupData = true;
                    return;
                }
            }
        }
    }

    int deployed() const
    {
        int count=0;
        for (int i=0; i<Infantry.Count(); ++i)
            if (Infantry[i]->House==&owner && !Infantry[i]->IsInLimbo) ++count;
        for (int i=0; i<Units.Count(); ++i)
            if (Units[i]->House==&owner && !Units[i]->IsInLimbo) ++count;
        return count;
    }

    void reinforce(int& next_infantry, int& next_vehicle, bool on_map)
    {
        release_unit(owner,owner.InfantryFactory);
        release_unit(owner,owner.UnitFactory);
        // A unit that loses its route leaves its team but is still on the
        // field. Count it too so an island cannot fill up with idle troops.
        if ((on_map ? deployed() : Teams.Count())>=6) return;
        if (Frame>=next_infantry && !owner.InfantryFactory && find(owner,barracks)) {
            produce(*InfantryTypes[0]);
            if (owner.InfantryFactory) next_infantry = Frame+168;
        }
        if (Frame>=next_vehicle && !owner.UnitFactory && find(owner,workshop)) {
            produce(*UnitTypes[0]);
            if (owner.UnitFactory) next_vehicle = Frame+320;
        }
    }

    bool recruit(FootClass* unit, TeamTypeClass& type, bool on_map)
    {
        if (unit->House!=&owner || unit->Team || unit->IsInLimbo || unit->IsTethered ||
            unit->HasAnyLink() || (unit->Get_Mission()!=MISSION_GUARD &&
                                   unit->Get_Mission()!=MISSION_GUARD_AREA)) return false;
        // Basic_Path disbands the team on failure. Space out retries using
        // the frame counter and unit ID, both saved by the original engine.
        if (on_map && unit->IsDroppedFromTeam && (Frame/4+unsigned(unit->Fetch_ID()))%48) return false;
        auto* team = new TeamClass(&type,&owner);
        if (!team->Add(unit)) {
            delete team;
            return false;
        }
        team->IsForcedActive = true;
        return true;
    }
};

Opponent::Opponent(BuildingTypeClass& yard, BuildingTypeClass& barracks, BuildingTypeClass& workshop,
                   bool restore)
    : orders(std::make_unique<Orders>(yard,barracks,workshop,restore)) {}

Opponent::~Opponent() = default;

bool Opponent::init(const Layout& layout)
{
    auto& enemy = orders->owner;
    enemy.Control.TechLevel = 10;
    enemy.Credits = 1200;
    enemy.Scheme = PlayerPtr->Scheme;
    auto* target = find(*PlayerPtr,orders->yard);
    if (!target) return false;
    Scen->Set_Waypoint(2,target->Get_Cell());
    auto* yard = new BuildingClass(&orders->yard,&enemy);
    auto* vehicle = new UnitClass(UnitTypes[0],PlayerPtr);
    auto* soldier = new InfantryClass(InfantryTypes[0],PlayerPtr);
    ++ScenarioInit;
    const bool placed = yard->Unlimbo(Coord(Cell(layout.away.x,layout.away.y)),DIR_N) &&
                        vehicle->Unlimbo(Coord(Cell(layout.vehicle.x,layout.vehicle.y)),DIR_E) &&
                        soldier->Unlimbo(Coord(Cell(layout.infantry.x,layout.infantry.y)),DIR_E);
    --ScenarioInit;
    if (!placed) return false;
    yard->Grand_Opening();
    return true;
}

void Opponent::tick(bool on_map)
{
    const bool home = find(*PlayerPtr,orders->yard);
    const bool away = find(orders->owner,orders->yard);
    if (!home || !away) {
        result = home ? Outcome::victory : away ? Outcome::defeat : Outcome::draw;
        return;
    }
    if (Frame%4) return;
    retire_scripts();
    orders->expand();
    orders->reinforce(next_infantry,next_vehicle,on_map);
    for (int i=0; i<Infantry.Count(); ++i)
        if (orders->recruit(Infantry[i],orders->infantry,on_map)) ++squads;
    for (int i=0; i<Units.Count(); ++i)
        if (orders->recruit(Units[i],orders->vehicles,on_map)) ++squads;
}
} // namespace ra2::simulation::production
