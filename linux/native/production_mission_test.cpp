// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the original production queues and harvesters with a generated map.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "ccini.h"
#include "cell.h"
#include "command.h"
#include "_command.h"
#include "index.h"
#include "conquer.h"
#include "house.h"
#include "houstype.h"
#include "goptions.h"
#include "mainloop.h"
#include "saveload.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "unit.h"
#include "unittype.h"
#include "aircraft.h"
#include "airctype.h"
#include "building.h"
#include "builtype.h"
#include "factory.h"
#include "infantry.h"
#include "infatype.h"
#include "event.h"
#include "queue.h"
#include "rules.h"
#include "_rules.h"
#include "production_mission_test.h"
#include "trial_naval.h"
#include "factory_session.h"
#include "trial_campaign.h"
#include "input_events.h"
#include "vox.h"

void Init_Commands();
extern bool SpeedControlEnabled;

namespace {
using namespace ra2::factory;

bool valid_buildings(int regular)
{
    // Neutral sites are appended after all player production types. An
    // imported battlefield can still add shelters after the three sites.
    if (BuildingTypes.Count() >= regular + 3 && engineers() &&
        !std::strcmp(BuildingTypes[regular]->Name(), "Revenue") &&
        !std::strcmp(BuildingTypes[regular + 1]->Name(), "Clinic") &&
        !std::strcmp(BuildingTypes[regular + 2]->Name(), "Garage")) regular += 3;
    if (BuildingTypes.Count() > regular && !std::strcmp(BuildingTypes[regular]->Name(), "Shelter")) ++regular;
    if (BuildingTypes.Count() > regular && engineers() && BuildingTypes[regular]->IsBridgeRepairHut &&
        !std::strcmp(BuildingTypes[regular]->Name(), "RepairHut")) ++regular;
    return BuildingTypes.Count() == regular;
}

bool active;
bool flight_range, harbour;
std::vector<Cell> deposits;

// In a base battle type 2 is the construction vehicle. Aircraft, when
// present, add a landing pad before the naval yard in BuildingTypes.
int dock_type() { return 5 + int(flight_range); }
int watch_type() { return dock_type() + int(harbour); }
int boat_type() { return Session.Type == GAME_NORMAL ? 2 : 3; }

bool valid_types(bool bases)
{
    if (!valid_buildings(watch_type() + int(defenses())) ||
        UnitTypes.Count() != 2 + int(bases) + (harbour ? 2 : 0) ||
        AircraftTypes.Count() != int(flight_range) ||
        (InfantryTypes.Count() != 1 && !engineers())) return false;
    if (std::strcmp(BuildingTypes[0]->Name(), "Hub") || std::strcmp(UnitTypes[1]->Name(), "Collector") ||
        (bases && std::strcmp(UnitTypes[2]->Name(), "Constructor"))) return false;
    if (flight_range && (std::strcmp(BuildingTypes[5]->Name(), "Pad") ||
                         std::strcmp(AircraftTypes[0]->Name(), "Kite"))) return false;
    return !harbour || (!std::strcmp(BuildingTypes[dock_type()]->Name(), "Dock") &&
                        !std::strcmp(UnitTypes[boat_type()]->Name(), "Launch") &&
                        !std::strcmp(UnitTypes[boat_type()+1]->Name(), "Ferry"));
}

void remember_deposits()
{
    // These generated rules disable ore growth and spread. Remember the
    // deposits once instead of scanning every cell on each panel repaint.
    Map.Reset_Iterator();
    while (auto *cell = Map.Iterate())
        if (cell->Tiberium_Type_Here() != TIBERIUM_NONE) deposits.push_back(cell->Fetch_CellID());
}
} // namespace

namespace ra2::factory {
Mission::Mission(bool skirmish)
{
    // An authored mission may enable both air and naval units. Its
    // rules, not the menu that launched it, determine the type indices.
    flight_range = RuleINI && RuleINI->Is_Present("Pad", "Helipad");
    harbour = RuleINI && RuleINI->Is_Present("Dock", "Naval");
    Debug_Map = false;
    Session.Type = skirmish ? GAME_SKIRMISH : GAME_NORMAL;
    Init_Commands();
    SpeedControlEnabled = true;
    GameActive = true;
}

Mission::~Mission()
{
    flight_range = harbour = false;
    active = false;
    deposits.clear();
    if (Session.Is_In_Game()) Session.Pause();
    TacticalActive = ScenarioActive = GameActive = false;
    if (Session.Type == GAME_SKIRMISH) {
        for (int i = 0; i < Session.Players.Count(); ++i) delete Session.Players[i];
        Session.Players.Clear();
        Session.MPGameMode = nullptr;
        Session.NumPlayers = 0;
        Session.Type = GAME_NORMAL;
    }
    Clear_Scenario();
    HotkeyCommands.Clear();
    for (int i = 0; i < AllCommands.Count(); ++i) delete AllCommands[i];
    AllCommands.Clear();
}
} // namespace ra2::factory

namespace {
// Fixed indices in the generated rules. Resolve them again after each load.
TechnoTypeClass *product(Item item)
{
    switch (item) {
        case Item::barracks: return BuildingTypes[1];
        case Item::workshop: return BuildingTypes[2];
        case Item::refinery: return BuildingTypes[3];
        case Item::power: return BuildingTypes[4];
        case Item::watch: return defenses() ? BuildingTypes[watch_type()] : nullptr;
        case Item::infantry: return InfantryTypes[0];
        case Item::engineer: return engineers() ? InfantryTypes[1] : nullptr;
        case Item::vehicle: return UnitTypes[0];
        case Item::harvester: return UnitTypes[1];
        case Item::pad: return flight_range ? BuildingTypes[5] : nullptr;
        case Item::aircraft: return flight_range ? AircraftTypes[0] : nullptr;
        case Item::shipyard: return harbour ? BuildingTypes[dock_type()] : nullptr;
        case Item::boat: return harbour ? UnitTypes[boat_type()] : nullptr;
        case Item::ferry: return harbour ? UnitTypes[boat_type()+1] : nullptr;
        default: return nullptr;
    }
}

FactoryClass *queue(TechnoTypeClass *type)
{
    const auto rtti = type->Fetch_RTTI();
    const int category = rtti == RTTI_BUILDINGTYPE ? static_cast<BuildingTypeClass *>(type)->BuildCat : 0;
    return PlayerPtr->Fetch_Factory(rtti, type->Naval, category);
}

Offer describe(TechnoTypeClass *type)
{
    Offer out;
    auto *factory = queue(type);
    const bool building = type->Fetch_RTTI() == RTTI_BUILDINGTYPE;
    out.cost = type->Cost_Of(PlayerPtr);
    out.building = building;
    if (building) {
        auto *b = static_cast<BuildingTypeClass *>(type);
        out.width = b->Width();
        out.height = b->Height();
    }
    if (factory) {
        out.count = factory->Total(type);
        if (factory->Is_Currently_Producing(type)) {
            out.percent = 100 * factory->Completion() / FactoryClass::STEP_COUNT;
            out.phase = factory->Has_Completed() ? Phase::ready :
                        factory->Is_Suspended() ? Phase::paused :
                        factory->Is_On_Hold() ? Phase::funds : Phase::working;
            return out;
        }
        if (out.count) {
            out.phase = Phase::queued;
            return out;
        }
        if (building && factory->Has_Production_Target()) return out;
    }
    if (type->Fetch_RTTI() == RTTI_AIRCRAFTTYPE && PlayerPtr->Is_Build_Limited(type)) return out;
    if (PlayerPtr->Can_Build(type, false, true) > 0 && type->Who_Can_Build_Me(false, true, true, PlayerPtr))
        out.phase = Phase::available;
    return out;
}

bool post(Item item, EventClass::EventType command)
{
    if (!active) return false;
    auto *type = product(item);
    if (!type) return false;
    const auto offer = describe(type);
    const auto rtti = type->Fetch_RTTI();
    if (command == EventClass::PRODUCE) {
        if (offer.phase == Phase::locked || offer.phase == Phase::ready) return false;
        if (rtti == RTTI_AIRCRAFTTYPE && offer.phase != Phase::paused && PlayerPtr->Is_Build_Limited(type))
            return false;
        if (rtti == RTTI_BUILDINGTYPE) {
            if (offer.phase != Phase::available && offer.phase != Phase::paused) return false;
            // A second click can arrive before the first request is processed.
            for (int i = 0; i < OutList.Count; ++i) {
                auto &e = OutList[i];
                if (e.Type != EventClass::PRODUCE || e.Data.Specific.Type != rtti) continue;
                // BuildCat=Combat uses the defense factory, even when both
                // buildings are constructed by the very same yard.
                const int id = e.Data.Specific.ID;
                if (id < 0 || id >= BuildingTypes.Count() ||
                    ((BuildingTypes[id]->BuildCat == 5) ==
                     (static_cast<BuildingTypeClass *>(type)->BuildCat == 5))) return false;
            }
        } else if (auto *factory = queue(type)) {
            // Each factory shares its queue across all of its unit types.
            // The current object doesn't count towards MaximumQueuedObjects.
            int count = offer.count;
            if (rtti == RTTI_UNITTYPE) {
                count = 0;
                for (int i = 0; i < UnitTypes.Count(); ++i)
                    if (UnitTypes[i]->Naval == type->Naval) count += factory->Total(UnitTypes[i]);
            } else if (rtti == RTTI_INFANTRYTYPE && engineers()) {
                count = factory->Total(InfantryTypes[0]) + factory->Total(InfantryTypes[1]);
            }
            if (offer.phase != Phase::paused && count > Rule->MaximumQueuedObjects)
                return false;
        }
    } else if (command == EventClass::SUSPEND) {
        if (offer.phase != Phase::working && offer.phase != Phase::funds) return false;
    } else if (!offer.count) return false;
    if (!OutList.Add(EventClass(PlayerPtr->HeapID, command, rtti, type->Fetch_Heap_ID(), type->Naval))) return false;
    // The trial panel submits orders without the original sidebar. Acknowledge
    // accepted local orders here. The game announces completions itself.
    if (command == EventClass::SUSPEND) VoxClass::Play("EVA_OnHold");
    else if (command == EventClass::ABANDON) VoxClass::Play("EVA_Canceled");
    else VoxClass::Play(rtti == RTTI_INFANTRYTYPE ? "EVA_Training" : "EVA_Building");
    return true;
}

BuildingTypeClass *pending(Item item)
{
    if (!active) return nullptr;
    auto *wanted = product(item);
    if (item != Item::none && (!wanted || wanted->Fetch_RTTI() != RTTI_BUILDINGTYPE)) return nullptr;
    auto *factory = wanted ? queue(wanted) : PlayerPtr->BuildingFactory;
    if (!wanted && (!factory || !factory->Has_Completed())) factory = PlayerPtr->Primary_ForDefenses;
    if (!factory || !factory->Has_Completed() || !factory->Get_Object()) return nullptr;
    auto *ready = static_cast<BuildingClass *>(factory->Get_Object())->Class;
    return !wanted || wanted == ready ? ready : nullptr;
}

bool valid(int x, int y)
{
    if (x < 0 || y < 0 || x >= MAP_CELL_W || y >= MAP_CELL_H) return false;
    const Cell cell(x, y);
    return Map.Is_Valid(cell) && Map.In_Local_Radar(cell, false);
}
} // namespace

namespace ra2::factory {
bool flight() { return flight_range; }
bool naval() { return harbour; }
bool defenses()
{
    const int id = watch_type();
    return BuildingTypes.Count() > id && !std::strcmp(BuildingTypes[id]->Name(), "Watch") &&
           BuildingTypes[id]->BuildCat == 5;
}
bool engineers()
{
    return InfantryTypes.Count() == 2 && InfantryTypes[1]->IsEngineer &&
           !std::strcmp(InfantryTypes[1]->Name(), "Fixer");
}

const char* product_name(Item item)
{
    const auto* type = active ? product(item) : nullptr;
    return type ? type->Name() : nullptr;
}

Item product_for(int type, int id)
{
    if (!active) return Item::none;
    for (int row = 0; row < products(); ++row) {
        auto item = item_at(row);
        auto* key = product(item);
        if (key && key->Fetch_RTTI() == type && key->Fetch_Heap_ID() == id) return item;
    }
    return Item::none;
}

State state(Item preferred)
{
    State s;
    if (!active) return s;
    s.frame = Frame;
    s.credits = PlayerPtr->Available_Money();
    s.supply = PlayerPtr->Power;
    s.drain = PlayerPtr->Drain;
    for (const auto &pos : deposits) {
        auto &cell = Map[pos];
        if (cell.Tiberium_Type_Here() != TIBERIUM_NONE) s.ore += cell.OverlayData;
    }
    for (int i = 0; i < products(); ++i) {
        const auto item = item_at(i);
        auto *type = product(item);
        const auto& offer = s.offers[int(item)] = describe(type);
        if (offer.building && offer.phase == Phase::ready && (s.ready == Item::none || item == preferred))
            s.ready = item;
    }
    for (int i = 0; i < Buildings.Count(); ++i) {
        auto *b = Buildings[i];
        if (b->House != PlayerPtr || b->IsInLimbo) continue;
        for (auto item : {Item::barracks, Item::workshop, Item::refinery, Item::power, Item::pad, Item::shipyard, Item::watch})
            if (b->Class == product(item)) ++s.offers[int(item)].deployed;
    }
    for (int i = 0; i < Aircraft.Count() && flight_range; ++i) {
        auto *air = Aircraft[i];
        if (air->House == PlayerPtr && !air->IsInLimbo) ++s.offers[int(Item::aircraft)].deployed;
    }
    for (int i = 0; i < Infantry.Count(); ++i) {
        auto *u = Infantry[i];
        if (u->House == PlayerPtr && !u->IsInLimbo) {
            const auto item = u->Class->IsEngineer ? Item::engineer : Item::infantry;
            ++s.offers[int(item)].deployed;
            if (harbour && on_island(u->Get_Cell().X, u->Get_Cell().Y)) ++s.landed;
        }
    }
    for (int i = 0; i < Units.Count(); ++i) {
        auto *u = Units[i];
        if (u->IsInLimbo || u->Class->DeploysInto) continue;
        if (u->House != PlayerPtr) {
            if (harbour && u->Class->Naval && !PlayerPtr->Is_Ally(u->House)) ++s.enemy_ships;
            continue;
        }
        auto item = u->Class->Harvester ? Item::harvester : Item::vehicle;
        if (u->Class->Naval) {
            item = u->Class->MaxPassengers ? Item::ferry : Item::boat;
            s.aboard += u->Cargo.How_Many();
            if (u->Cargo.How_Many() && on_island(u->Get_Cell().X, u->Get_Cell().Y)) s.at_island = true;
        } else if (harbour && on_island(u->Get_Cell().X, u->Get_Cell().Y)) {
            ++s.landed;
        }
        ++s.offers[int(item)].deployed;
        if (u->Class->Harvester) s.cargo += int(u->Storage.Get_Total_Amount());
    }
    return s;
}

bool step()
{
    if (!active || Main_Loop()) return false;
    // Unlimbo calculates the base center before registering a new building.
    // After deploying the first human yard, the AI needs a valid enemy zone
    // even if the player doesn't build anything else.
    if (Session.Type == GAME_SKIRMISH && PlayerPtr->Buildings.Count() && PlayerPtr->Get_Base_Center() == CELL_NONE)
        PlayerPtr->Recalc_Center();
    return true;
}
bool order(Item item) { return post(item, EventClass::PRODUCE); }
bool suspend(Item item) { return post(item, EventClass::SUSPEND); }
bool cancel(Item item) { return post(item, EventClass::ABANDON); }

bool harvest()
{
    if (!active || !state().offers[int(Item::refinery)].deployed) return false;
    bool ordered = false;
    for (int i = 0; i < Units.Count(); ++i) {
        auto *u = Units[i];
        if (u->House != PlayerPtr || !u->Class->Harvester || u->IsInLimbo || u->IsTethered) continue;
        if (OutList.Add(EventClass(PlayerPtr->HeapID, u, MISSION_HARVEST, {}, TargetClass(), TargetClass()))) {
            // The H shortcut posts directly to the queue. Give the same
            // acknowledgement as a click on ore, once for the entire group.
            if (!ordered) u->VoiceHarvest();
            ordered = true;
        }
    }
    return ordered;
}

bool can_place(int x, int y, Item item)
{
    auto *type = pending(item);
    if (!type || !valid(x, y)) return false;
    const int level = Map[Cell(x, y)].Height;
    auto level_ground = [level](int px, int py) {
        if (!valid(px, py)) return false;
        auto &cell = Map[Cell(px, py)];
        return !cell.Ramp && cell.Height == level && Map.In_Local_Radar(&cell, true) &&
               (!Rule->Shroud || !Map.Is_Shrouded(cell.Cell_Coord()));
    };
    for (int i = 0; i < type->Width(); ++i)
        for (int j = 0; j < type->Height(); ++j)
            if (!level_ground(x + i, y + j)) return false;
    // The generated refinery's unloading cell and the vehicle factory's
    // exit are just beyond their foundations. Keep them clear both ways.
    const int width = type->Width(), height = type->Height();
    if (type->IsDockUnload || (type->IsWeaponsFactory && !type->Naval)) {
        if (!level_ground(x + width, y + 1) || Map[Cell(x + width, y + 1)].Cell_Building() ||
            Map[Cell(x + width, y + 1)].Cell_Terrain()) return false;
    }
    for (int i = 0; i < Buildings.Count(); ++i) {
        auto *b = Buildings[i];
        if (b->IsInLimbo || b->Class->Naval || (!b->Class->IsDockUnload && !b->Class->IsWeaponsFactory)) continue;
        const auto origin = b->Get_Cell();
        const int ex = origin.X + b->Class->Width(), ey = origin.Y + 1;
        if (x <= ex && ex < x + width && y <= ey && ey < y + height) return false;
    }
    const Cell cell(x, y);
    return type->Legal_Placement(cell, PlayerPtr) &&
           Map.Passes_Proximity_Check(type, PlayerPtr->HeapID, type->Occupy_List(true), cell);
}

bool place(int x, int y, Item item)
{
    if (!can_place(x, y, item)) return false;
    auto *type = pending(item);
    return OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::PLACE, RTTI_BUILDING,
                                  type->Fetch_Heap_ID(), type->Naval, Cell(x, y)));
}
} // namespace ra2::factory

bool reset_production_mission(const char *save)
{
    return Mission::reset(false, save);
}

bool ra2::factory::Mission::network(bool enable)
{
    // Network games load their rules before entering the production panel.
    // Detect optional aircraft and engineers independently of the offline mode.
    flight_range = enable && AircraftTypes.Count() == 1;
    harbour = enable && RuleINI && RuleINI->Is_Present("Dock", "Naval");
    active = enable && (Session.Type == GAME_IPX || Session.Type == GAME_NULL_MODEM) && Session.Is_In_Game() && PlayerPtr && valid_types(true);
    deposits.clear();
    if (active) remember_deposits();
    return active == enable;
}

bool ra2::factory::Mission::reset(bool skirmish, const char *save, trial::Campaign* campaign, int seed)
{
    const auto game = skirmish ? GAME_SKIRMISH : GAME_NORMAL;
    const bool had_engineers = save && engineers();
    if (Session.Type != game) return false;
    if (save && !Can_Load_Game(save, game)) return false;
    active = false;
    deposits.clear();
    if (Session.Is_In_Game()) Session.Pause();
    TacticalActive = ScenarioActive = false;
    PlayerWins = PlayerLoses = PlayerRestarts = PlayerAborts = false;
    GameActive = true;
    SpecialDialog = SDLG_NONE;
    if (!save) {
        Scen->RandomNumber = Seed = seed;
        NonCriticalRandomNumber = Seed;
    }
    if (campaign) {
        if (!campaign->load(save)) return false;
    } else if (save ? !Load_Game(save) : !Read_Scenario("MISSION.MAP")) return false;
    if (!PlayerPtr || !valid_types(skirmish) || (save && had_engineers != engineers())) return false;
    if (skirmish && (Houses.Count() != Session.MaxPlayers + 2 || PlayerPtr != Houses[0] ||
                     Houses[1]->IsHuman)) return false;
    remember_deposits();
    TacticalActive = ScenarioActive = true;
    Session.Resume();
    Options.GameSpeed = 0;
    active = Session.Is_In_Game();
    return active;
}

namespace {
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "production:%d frame %d: %s\n", __LINE__, Frame, #expr); return 1; } } while (false)

int exercise(bool resume)
{
    if (!resume) {
        CHECK(state().ore == 48 && state().credits == 15000);
        CHECK(!order(Item::infantry) && !order(Item::vehicle) && !harvest());
        for (int i = 0; i < 3; ++i) CHECK(step());
        struct Build { Item item; int x, y; };
        for (const auto &b : {Build{Item::barracks, 13, 19}, Build{Item::workshop, 19, 17},
                              Build{Item::refinery, 16, 22}}) {
            CHECK(order(b.item) && !order(Item::power));
            for (int i = 0; i < 300 && state().ready == Item::none; ++i) CHECK(step());
            CHECK(state().ready == b.item && !place(16, 18) && !can_place(-1, 20));
            CHECK(place(b.x, b.y));
            for (int i = 0; i < 26; ++i) CHECK(step());
            CHECK(state().offers[int(b.item)].deployed == 1 && state().ready == Item::none);
        }
        CHECK(state().drain == 130 && state().supply == 200 && state().credits == 14280);
        CHECK(order(Item::infantry) && order(Item::vehicle));
    }
    while (Frame < 1150) {
        CHECK(step());
        const auto s = state();
        if (!resume && Frame == 380) {
            CHECK(PlayerPtr->InfantryFactory && PlayerPtr->UnitFactory);
            CHECK(Save_Game("factory.sav", L"Production test", false));
        }
        if (!resume && Frame == 555) {
            CHECK(s.cargo > 0);
            CHECK(Save_Game("cargo.sav", L"Mining test", false));
        }
        if (Frame > 380) {
            CHECK(Units.Count() == 2 && Infantry.Count() == 1);
            auto *miner = Units[0], *vehicle = Units[1];
            auto *soldier = Infantry[0];
            std::printf("tick %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",
                        Frame, s.credits, s.ore, s.cargo, s.offers[int(Item::vehicle)].percent,
                        s.offers[int(Item::infantry)].percent, miner->PositionCoord.X, miner->PositionCoord.Y,
                        miner->Get_Mission(), vehicle->PositionCoord.X, vehicle->PositionCoord.Y,
                        vehicle->Get_Mission(), soldier->PositionCoord.X, soldier->PositionCoord.Y, soldier->Get_Mission());
        }
    }
    const auto s = state();
    CHECK(s.offers[int(Item::vehicle)].deployed == 1 && s.offers[int(Item::infantry)].deployed == 1);
    CHECK(s.offers[int(Item::harvester)].deployed == 1 && s.credits == 14300);
    CHECK((48 - s.ore - s.cargo) * 40 == s.credits - 13980);
    return 0;
}

int exercise_miner()
{
    CHECK(reset_production_mission("cargo.sav") && Frame == 555);
    // Session::Resume temporarily locks mouse input, including after a load.
    for (int i = 0; i < 5; ++i) CHECK(step());
    auto click = [](const Coord &where) {
        Point2D pixel;
        return TacticalMap->Coord_To_Pixel(where, pixel) &&
               ra2::events::push_click(SDL_Point{pixel.X + TacticalRect.X, pixel.Y + TacticalRect.Y});
    };
    auto *miner = Units[0];
    CHECK(miner->Class->Harvester && click(miner->PositionCoord));
    for (int i = 0; i < 5; ++i) CHECK(step());
    CHECK(CurrentObject.Count() == 1 && CurrentObject[0] == miner);
    const Cell site(21, 22);
    CHECK(click(site.As_Coord()) && order(Item::power));
    bool moved = false;
    for (int i = 0; i < 140; ++i) {
        CHECK(step());
        moved |= miner->Get_Mission() == MISSION_MOVE;
        if (Map[site].Cell_Techno() == miner && state().ready == Item::power) break;
    }
    CHECK(moved && Map[site].Cell_Techno() == miner && state().ready == Item::power);
    CHECK(!place(site.X, site.Y));
    CHECK(harvest());
    for (int i = 0; i < 300 && !can_place(site.X, site.Y); ++i) CHECK(step());
    CHECK(place(site.X, site.Y) && step());
    CHECK(Map[site].Cell_Building() && miner->Get_Cell() != site);
    return 0;
}

int exercise_controls()
{
    const auto offer = [](Item item) { return state().offers[int(item)]; };
    CHECK(!reset_production_mission("missing.sav") && Frame == 1150);
    CHECK(reset_production_mission("factory.sav") && Frame == 380);
    CHECK(offer(Item::infantry).phase == Phase::working && offer(Item::vehicle).count == 1);
    CHECK(suspend(Item::infantry) && order(Item::harvester) && step());
    const int percent = offer(Item::infantry).percent;
    CHECK(percent > 0 && offer(Item::infantry).phase == Phase::paused);
    CHECK(offer(Item::harvester).phase == Phase::queued);
    CHECK(cancel(Item::harvester) && step());
    CHECK(!offer(Item::harvester).count && offer(Item::vehicle).count == 1);
    CHECK(offer(Item::infantry).percent == percent && order(Item::infantry) && step());
    CHECK(offer(Item::infantry).phase == Phase::working && order(Item::infantry) && step());
    CHECK(offer(Item::infantry).count == 2 && cancel(Item::infantry) && step());
    CHECK(offer(Item::infantry).count == 1 && harvest() && step());
    CHECK(order(Item::power) && step() && cancel(Item::power) && step());
    CHECK(!offer(Item::power).count && order(Item::power));
    for (int i = 0; i < 150 && state().ready == Item::none; ++i) CHECK(step());
    CHECK(state().ready == Item::power && Save_Game("ready.sav", L"Ready to place", false));
    CHECK(reset_production_mission("ready.sav") && state().ready == Item::power);
    CHECK(!place(23, 23) && !place(99999, 1));
    CHECK(!place(19, 23) && !place(24, 18) && place(15, 15));
    for (int i = 0; i < 40; ++i) CHECK(step());
    CHECK(offer(Item::power).deployed == 1 && state().supply == 300);
    CHECK(order(Item::harvester));
    for (int i = 0; i < 180 && offer(Item::harvester).deployed == 1; ++i) CHECK(step());
    CHECK(offer(Item::harvester).deployed == 2);
    CHECK(reset_production_mission() && !Frame && Buildings.Count() == 1);
    CHECK(!Units.Count() && !Infantry.Count() && state().ore == 48 && !harvest());
    return 0;
}
} // namespace

int run_production_mission(int (*play)())
{
    Mission mission(false);
    const auto *slot = play ? nullptr : std::getenv("RA2_TEST_FACTORY_SAVE");
    const bool cargo = slot && !std::strcmp(slot, "cargo");
    const char *file = cargo ? "cargo.sav" : slot ? "factory.sav" : nullptr;
    CHECK(reset_production_mission(file));
    if (play) return play();
    CHECK(Frame == (cargo ? 555 : slot ? 380 : 0));
    CHECK(!exercise(file != nullptr));
    if (!slot) {
        CHECK(!exercise_controls());
        CHECK(!exercise_miner());
    }
    std::puts("Native production, training, vehicle exit and harvesting OK");
    return 0;
}
