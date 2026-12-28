// SPDX-License-Identifier: GPL-3.0-or-later
// The original skirmish AI controls each computer's production and orders.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "ccini.h"
#include "preview.h"
#include "overlay.h"
#include "terrain.h"
#include "cell.h"
#include "conquer.h"
#include "house.h"
#include "lan_diplomacy.h"
#include "houstype.h"
#include "goptions.h"
#include "saveload.h"
#include "scenario.h"
#include "session.h"
#include "unit.h"
#include "aircraft.h"
#include "unittype.h"
#include "building.h"
#include "builtype.h"
#include "infantry.h"
#include "infatype.h"
#include "event.h"
#include "queue.h"
#include "rules.h"
#include "_rules.h"
#include "multiplayer.h"
#include "team.h"
#include "base_mission_test.h"
#include "factory_session.h"
#include "engine_skirmish.h"
#include "lan_mission_test.h"

void Init_Game_Modes();

extern int (*TrialTransportWaypoint)(HouseClass*, int);
extern Cell (*TrialShipyard)(HouseClass*);

namespace {
using namespace ra2::factory;

bool base_session()
{
    return Session.Type == GAME_SKIRMISH || Session.Type == GAME_IPX || Session.Type == GAME_NULL_MODEM;
}

bool live(const TechnoClass *unit, const HouseClass *owner)
{
    return unit->House == owner && !unit->IsInLimbo && unit->Strength > 0;
}

// The human occupies slot 0. The remaining starts belong to individual AIs.
bool prepare_players()
{
    const char* players = std::getenv("RA2_TRIAL_PLAYERS");
    if (players && (*players < '2' || *players > '8' || players[1])) return false;
    Session.MaxPlayers = players ? *players - '0' : 2;
    Session.NumPlayers = 1;
    const int side = preferred_skirmish_side();
    Session.PrefColor = side;
    Init_Game_Modes();
    Session.MPGameMode = MultiplayerGameMode::Get(1);
    if (!Session.MPGameMode) return false;
    Session.Options.MPModeIndex = 1;
    Session.Options.ScenarioIndex = -1;
    std::strcpy(Session.ScenarioFileName, "MISSION.MAP");
    Session.Options.Bases = true;
    if (!ra2::game::configure_computers(1, side)) return false;
    const auto teams = ra2::game::team_code();
    Session.Options.Credits = Rule->MPMoney;
    Session.Options.FogOfWar = Rule->FogOfWar;
    ra2::factory::battle_rules();
    if (!Rule->Do_HouseTypes(*RuleINI) || HouseTypes.Count() < 4) return false;
    for (int i = 0; i < HouseTypes.Count(); ++i) HouseTypes[i]->Read_INI(*RuleINI);

    auto human = std::make_unique<NodeNameType>();
    std::memcpy(human->Name, L"Host", sizeof(L"Host"));
    human->Set_Country(side);
    human->Set_Start(0);
    human->Set_Color(side);
    if (ra2::trial::configured_battle()) {
        Session.Options.GameSpeed = ra2::trial::opening_speed();
        // The dialog may have empty AI rows. Only occupied seats are
        // present in the generated rules, in their original display order.
        for (int i = 0; i < Session.MaxPlayers; ++i) {
            ra2::trial::StartSlot slot;
            if (!ra2::trial::start_slot(i, slot)) return false;
            if (!i) {
                human->Set_Country(slot.country);
                human->Set_Color(slot.color);
                human->Set_Start(slot.start);
                Session.PrefColor = slot.color;
            } else {
                auto& ai = Session.Options.AISlots;
                ai.Countries[i-1] = slot.country;
                ai.Colors[i-1] = slot.color;
                ai.Starts[i-1] = slot.start;
            }
        }
    }
    const int team = ra2::game::team_at(teams, 0);
    human->Set_Team(team < 0 ? -2 : team);
    human->Player.SquadID = human->Player.ProcessTime = -1;
    if (!Session.Players.Add(human.get())) return false;
    human.release();
    return true;
}

// The map stores assembly sites at 100..107 and shipyards at 110..117,
// in seat order. No player's local camera or selection enters these orders.
bool island_seat(int slot)
{
    return slot >= 0 && slot < Session.MaxPlayers && slot < Houses.Count() && Houses[slot];
}

int transport_waypoint(HouseClass* owner, int waypoint)
{
    if (!owner || !island_seat(owner->HeapID) || (waypoint != 90 && waypoint != 92)) return waypoint;
    const int home = owner->HeapID;
    if (waypoint == 90) return 100 + home;
    const auto enemy = [owner](int i) {
        return island_seat(i) && i != owner->HeapID && !Houses[i]->IsDefeated && !owner->Is_Ally(Houses[i]);
    };
    if (enemy(owner->Enemy)) return 100 + owner->Enemy;
    for (int n = 1; n < Session.MaxPlayers; ++n) {
        const int slot = (home + n) % Session.MaxPlayers;
        if (enemy(slot)) return 100 + slot;
    }
    return 100 + home;
}

Cell shipyard(HouseClass* owner)
{
    return owner && island_seat(owner->HeapID) ? Scen->Get_Waypoint_Cell(110 + owner->HeapID) : CELL_NONE;
}
} // namespace

namespace ra2::factory {
void battle_rules()
{
    const bool islands = RuleINI->Get_Bool("TrialLanding", "MultiIsland", false);
    TrialTransportWaypoint = islands ? transport_waypoint : nullptr;
    TrialShipyard = islands ? shipyard : nullptr;
    constexpr auto section = "MultiplayerDialogSettings";
    Session.Options.UnitCount = RuleINI->Get_Int(section, "UnitCount", 0);
    Session.Options.ShortGame = RuleINI->Get_Bool(section, "ShortGame", true);
    Session.Options.MCVRedeploy = RuleINI->Get_Bool(section, "MCVRedeploys", false);
    Session.Options.Goodies = RuleINI->Get_Bool(section, "Crates", false);
    Session.Options.BuildOffAlly = RuleINI->Get_Bool(section, "BuildOffAlly", false);
    Session.Options.BridgeDestruction = RuleINI->Get_Bool(section, "BridgeDestruction", false);
    // Multiplayer copies Special back into the scenario at the end of loading.
    Special.IsDestroyBridges = Session.Options.BridgeDestruction;
}

bool starting_armies(int players)
{
    const int count = Session.Options.UnitCount;
    if (count < 0 || count > 10 || players < 2 || Houses.Count() < players) return false;
    // Starting combat units are interleaved with the mobile yards in Units.
    // Find them by owner, not by the player's position in the vector.
    for (int i = 0; i < players; ++i) {
        auto* house = Houses[i];
        int yards = 0, cars = 0, soldiers = 0;
        for (int j = 0; j < Units.Count(); ++j) {
            const auto* u = Units[j];
            if (!live(u, house)) continue;
            if (u->Class->DeploysInto && u->Strength == 200) ++yards;
            else if (u->Class == UnitTypes[0]) ++cars;
            else return false;
        }
        for (int j = 0; j < Infantry.Count(); ++j) {
            const auto* u = Infantry[j];
            if (!live(u, house)) continue;
            if (u->Class != InfantryTypes[0]) return false;
            ++soldiers;
        }
        if (count) std::printf("ra2: starting seat %d, %d yards, %d vehicles, %d infantry, %d credits\n",
                               i + 1, yards, cars, soldiers, int(house->Available_Money()));
        if (yards != 1 || cars + soldiers > count) return false;
        if (Session.Type == GAME_SKIRMISH) {
            // GenerateStartingUnits refunds the remaining budget after
            // exhausting its placement attempts on a crowded island.
            const int car = UnitTypes[0]->Raw_Cost(), man = InfantryTypes[0]->Raw_Cost();
            const int unspent = count * ((car + man + 1) / 2) - cars * car - soldiers * man;
            const int starting = Rule->MPMoney * (house->IsHuman ? 1 : 2);
            if (house->Available_Money() != starting + (unspent > 0 ? unspent : 0)) return false;
        }
    }
    return true;
}

static Base inspect(HouseClass* owner)
{
    Base result;
    if (!base_session() || Houses.Count() < 2) return result;
    if (!owner) return result;
    result.credits = owner->Available_Money();
    Cell center = CELL_NONE;
    for (int i = 0; i < Buildings.Count(); ++i) {
        auto *b = Buildings[i];
        if (!live(b, owner)) continue;
        ++result.buildings;
        const bool yard = b->Class == BuildingTypes[0];
        if (center == CELL_NONE || yard) center = b->Center_Coord().As_Cell();
        result.deployed |= yard;
    }
    for (int i = 0; i < Units.Count(); ++i) {
        auto *unit = Units[i];
        if (!live(unit, owner)) continue;
        if (unit->Class->DeploysInto) {
            result.mobile = true;
            if (!result.deployed) center = unit->Get_Cell();
        } else if (!unit->Class->Harvester) ++result.troops;
    }
    for (int i = 0; i < Infantry.Count(); ++i)
        if (live(Infantry[i], owner)) ++result.troops;
    for (int i = 0; i < Aircraft.Count(); ++i)
        if (live(Aircraft[i], owner)) ++result.troops;
    result.x = center.X;
    result.y = center.Y;
    return result;
}

Base base_at(int seat)
{
    return seat < 0 || seat >= Houses.Count() ? Base{} : inspect(Houses[seat]);
}

Base base(bool enemy)
{
    if (!enemy) return inspect(PlayerPtr);
    if (Houses.Count() < 2) return {};
    if (Session.MaxPlayers <= 2)
        return inspect(Houses[PlayerPtr == Houses[0] ? 1 : 0]);
    // The panel shows total enemy strength. A camera jump always uses
    // one specific seat and must not expose a hidden base position.
    Base total;
    for (int seat = 0; seat < Session.MaxPlayers && seat < Houses.Count(); ++seat) {
        if (Houses[seat] == PlayerPtr || game::allied_with_player(Houses[seat])) continue;
        auto other = base_at(seat);
        total.credits += other.credits;
        total.mobile |= other.mobile;
        total.deployed |= other.deployed;
        total.buildings += other.buildings;
        total.troops += other.troops;
    }
    return total;
}

bool deploy()
{
    if (!base_session() || !Session.Is_In_Game() || !PlayerPtr) return false;
    for (int i = 0; i < Units.Count(); ++i) {
        auto *unit = Units[i];
        if (live(unit, PlayerPtr) && unit->Class->DeploysInto && unit->Get_Mission() != MISSION_UNLOAD) {
            for (int j = 0; j < OutList.Count; ++j)
                if (OutList[j].Type == EventClass::DEPLOY) return false;
            return OutList.Add(EventClass(PlayerPtr->HeapID, EventClass::DEPLOY, TargetClass(unit)));
        }
    }
    return false;
}

int select_army()
{
    if (!base_session() || !Session.Is_In_Game() || !PlayerPtr) return 0;
    Unselect_All();
    const auto select = [](TechnoClass *unit) {
        if (live(unit, PlayerPtr) && unit->CanBeSelectedNow()) unit->Select();
    };
    for (int i = 0; i < Units.Count(); ++i) {
        auto* type = Units[i]->Class;
        if (type == UnitTypes[0] || (type->Naval && !type->MaxPassengers)) select(Units[i]);
    }
    for (int i = 0; i < Infantry.Count(); ++i)
        if (!Infantry[i]->Class->IsEngineer) select(Infantry[i]);
    // CanBeSelectedNow excludes tethered units. A plane on its own pad is
    // directly selectable, just as with a click on the parked aircraft.
    for (int i = 0; i < Aircraft.Count(); ++i)
        if (live(Aircraft[i], PlayerPtr) && !Aircraft[i]->Deactivated) Aircraft[i]->Select();
    return CurrentObject.Count();
}
} // namespace ra2::factory

bool reset_base_mission(const char *save, int seed)
{
    return Mission::reset(true, save, nullptr, seed) && sync_skirmish_sides(save != nullptr) &&
           (save || starting_armies(Session.MaxPlayers));
}

namespace {
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "base:%d frame %d: %s\n", __LINE__, Frame, #expr); return 1; } } while (false)
constexpr int checkpoint = 540;
constexpr const char *saved = "base.sav";

void trace()
{
    const auto human = base(), ai = base(true);
    std::printf("tick %d %d %d %d %d %d %d", Frame, human.buildings, ai.buildings, ai.credits,
                ai.troops, Teams.Count(), int(PlayerLoses));
    // Save/load restores each object class in its own list. The combined
    // Technos array may have a different order after deserialization.
    auto objects = [](const auto &items) {
        for (int i = 0; i < items.Count(); ++i) {
            TechnoClass *t = items[i];
            std::printf(" %d.%d.%d.%d.%d.%d.%d.%d", t->House->HeapID, int(t->Fetch_RTTI()),
                        t->TClass->Fetch_Heap_ID(), t->PositionCoord.X, t->PositionCoord.Y,
                        t->Strength, int(t->Get_Mission()), int(t->IsInLimbo));
        }
    };
    objects(Buildings);
    objects(Units);
    objects(Infantry);
    std::putchar('\n');
}

int exercise(bool resume)
{
    if (!resume) {
        CHECK(Frame == 0 && base().mobile && base(true).mobile && base().credits == 10000);
        CHECK(!base().troops && !base(true).troops && !state().offers[int(Item::vehicle)].deployed);
        CHECK(!order(Item::workshop) && !select_army());
        while (Frame < 5) CHECK(step());
        CHECK(deploy() && !deploy());
    }
    bool attacked = false, mined = false, income = false;
    int last = base(true).credits;
    while (Frame < 2400) {
        const bool running = step();
        if (Frame == 45) CHECK(base().deployed && base(true).deployed && !deploy());
        if (Frame == checkpoint) {
            CHECK(base().buildings == 1 && base(true).buildings == 5);
            CHECK(Teams.Count() && base(true).troops && Save_Game(saved, L"Base test", false));
        }
        if (Frame > checkpoint && running) {
            trace();
            const auto ai = base(true);
            income |= ai.credits > last;
            last = ai.credits;
            for (int i = 0; i < Units.Count(); ++i) {
                auto *unit = Units[i];
                if (!live(unit, Houses[1])) continue;
                if (unit->Class->Harvester) mined |= unit->Storage.Get_Total_Amount() > 0;
                else attacked |= unit->Get_Mission() == MISSION_ATTACK && unit->TarCom;
            }
        }
        if (!running) break;
    }
    CHECK(PlayerLoses && !PlayerWins && attacked && mined && income);
    CHECK(!base().buildings && base(true).buildings == 5);
    CHECK(!reset_base_mission("missing.sav"));
    CHECK(reset_base_mission() && Frame == 0 && base().mobile && base(true).mobile);
    CHECK(!base().buildings && !base(true).buildings && !Teams.Count());
    std::puts("Native base expansion, mining, attack and restart OK");
    return 0;
}
} // namespace

// A .SED normally follows an interactive map preview. The Linux map
// exporter starts with a generated theater, without entering a match.
int generate_battlefield()
{
    Mission mission(true);
    CHECK(prepare_players());
    std::strcpy(Session.ScenarioFileName, "MISSION.SED");
    TacticalActive = ScenarioActive = false;
    PlayerWins = PlayerLoses = PlayerRestarts = PlayerAborts = false;
    GameActive = true;
    SpecialDialog = SDLG_NONE;
    Scen->RandomNumber = Seed = 12345;
    NonCriticalRandomNumber = Seed;
    CHECK(Read_Scenario(Session.ScenarioFileName));
    CHECK(Scen->IsRandom && Units.Count() == Session.MaxPlayers);
    for (int seat = 0; seat < Session.MaxPlayers; ++seat) {
        const Cell c = Scen->Get_Waypoint_Cell(seat);
        CHECK(Map.Is_Valid(c) && Map.In_Radar(c));
        for (int earlier = 0; earlier < seat; ++earlier)
            CHECK(c != Scen->Get_Waypoint_Cell(earlier));
    }
    if (const char* check = std::getenv("RA2_RANDOM_WATER"); check && *check == '1') {
        bool water = false, shore = false;
        Map.Reset_Iterator();
        while (auto* tile = Map.Iterate()) {
            if (!Map.In_Local_Radar(tile->Fetch_CellID(), false)) continue;
            water |= tile->Is_Tile_Water();
            shore |= tile->Is_Tile_Shore();
        }
        CHECK(water && shore);
    }
    // Preserve the original map and preview formats. Starting vehicles
    // belong to the selected game mode, so do not include them in the file.
    CCINIClass ini;
    Scen->IsMultiplayerOnly = true;
    Scen->UIName[0] = 0;
    std::memcpy(Scen->Description, L"Random battlefield", sizeof(L"Random battlefield"));
    CHECK(Scen->Write_INI(ini, true));
    ini.Put_Bool("Basic", "Official", false);
    ini.Put_Int("Basic", "MaxPlayer", Session.MaxPlayers);
    MapPreviewClass preview;
    preview.Create_Preview();
    preview.Write_INI(ini);
    Map.Write_INI(ini);
    ini.Put_Int("Map", "TrialTileSet", 1);
    TerrainClass::Write_INI(ini);
    OverlayClass::Write_INI(ini);
    RawFileClass result("RANDOM.MAP");
    CHECK(ini.Save(result, true));
    std::printf("ra2: generated %d x %d battlefield for %d players\n",
                Map.LocalRect.Width, Map.LocalRect.Height, Session.MaxPlayers);
    return 0;
}

int run_base_mission(int (*play)())
{
    Mission mission(true);
    const bool resume = !play && std::getenv("RA2_TEST_BASE_RESUME");
    CHECK(prepare_players());
    CHECK(reset_base_mission(resume ? saved : nullptr));
    if (!resume) {
        for (int i = 1; i < Session.MaxPlayers; ++i) {
            CHECK(base_at(i).mobile && !Houses[i]->IsHuman);
            CHECK(Houses[i]->Difficulty == Session.Options.AISlots.Difficulties[i-1]);
        }
        if (Session.MaxPlayers > 2) std::printf("ra2: %d skirmish AIs\n", Session.MaxPlayers - 1);
        std::printf("ra2: base credits %d, AI %d, firepower %.2f, build time %.2f, opponent credits %d\n",
                    base().credits, int(Houses[1]->Difficulty),
                    Houses[1]->FirepowerBias, Houses[1]->BuildSpeedBias, base(true).credits);
    }
    if (ra2::trial::configured_battle()) {
        std::printf("ra2: skirmish field %d, credits %d, speed %d, %d players\n",
                    RuleINI->Get_Int("TrialSkirmish", "Map", -1) + 1,
                    int(Session.Options.Credits), ra2::trial::opening_speed(), Session.MaxPlayers);
    }
    if (play) return play();
    CHECK(Frame == (resume ? checkpoint : 0));
    return exercise(resume);
}
