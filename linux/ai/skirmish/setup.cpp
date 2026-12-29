// SPDX-License-Identifier: GPL-3.0-or-later
// Use the installed Battle rules, map catalog and skirmish player slots.
#include "setup.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <ostream>
#include <strings.h>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "_keyboar.h"
#include "keyboard.h"
#include "ccfile.h"
#include "ccini.h"
#include "conquer.h"
#include "goptions.h"
#include "house.h"
#include "houstype.h"
#include "multiplayer.h"
#include "netshare.h"
#include "event.h"
#include "queue.h"
#include "rules.h"
#include "_rules.h"
#include "scenario.h"
#include "session.h"
#include "side.h"

extern bool UserInputLocked;

namespace ra2::bot {
namespace {
bool fail(const char* message)
{
    std::fprintf(stderr, "ra2: skirmish: %s\n", message);
    return false;
}

// The engine uses UTF-16, even when the host's libc uses wider wchar_t.
template<class Char>
void quote(std::ostream& out, const Char* text)
{
    out << '"';
    while (*text) {
        const auto c = static_cast<unsigned short>(*text++);
        if (c >= 32 && c < 127 && c != '"' && c != '\\') out << char(c);
        else {
            char escaped[7];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", unsigned(c));
            out << escaped;
        }
    }
    out << '"';
}

bool load_countries()
{
    if (!Rule->Do_HouseTypes(*RuleINI) || !Rule->Do_Sides(*RuleINI))
        return fail("missing Countries or Sides in the installed rules");
    for (int i = 0; i < HouseTypes.Count(); ++i) HouseTypes[i]->Read_INI(*RuleINI);
    return true;
}

bool playable(const HouseTypeClass* country)
{
    // Match the ten country slots of the original selector in gdlgsupp.cpp.
    // Random, observer and passive houses are not playable country names.
    return country && country->House >= 0 && country->House <= 9 && country->IsMultiplay &&
           !country->IsMultiplayPassive && country->UIName && *country->UIName &&
           country->Side >= 0 && country->Side < Sides.Count() && Sides[country->Side];
}

int country_index(const std::string& name)
{
    // Only accept INI identifiers. From_Name also accepts display names.
    for (int i = 0; i < HouseTypes.Count(); ++i) {
        const auto* country = HouseTypes[i];
        if (playable(country) && !strcasecmp(country->Name(), name.c_str())) return i;
    }
    return -1;
}

struct Field {
    int index = -1;
    int width = 0, height = 0;
    int start[2]{};
    MultiMission* entry() const { return Session.Scenarios[index]; }
};

bool inspect(MultiplayerGameMode& mode, int index, Field& field)
{
    auto* map = Session.Scenarios[index];
    if (!map || !map->Get_Official() || map->Is_Random_Map() || !mode.IsMapAllowed(map)) return false;
    CCFileClass file(map->Get_Filename());
    INIClass ini;
    if (!file.Is_Available(false) || !ini.Load(file)) return false;
    field.index = index;
    for (int i = 0; i < MAX_PLAYERS; ++i) {
        const char key[] = {char('0' + i), 0};
        const int value = ini.Get_Int("Waypoints", key, -1);
        if (i < 2) {
            // Match ScenarioClass::Read_Waypoints. An invalid coordinate would
            // let the game generate a new start rather than honor the slot.
            if (value <= 0 || value % 1000 >= MAP_CELL_W || value / 1000 >= MAP_CELL_H) return false;
            field.start[i] = value;
        } else if (value >= 0) return false;
    }
    const auto size = ini.Get_Rect("Map", "Size", Rect(0, 0, 0, 0));
    field.width = size.Width;
    field.height = size.Height;
    return field.width > 0 && field.width <= MAP_CELL_W && field.height > 0 &&
           field.height <= MAP_CELL_H && field.start[0] != field.start[1];
}

void describe(std::ostream& out, const Field& map)
{
    out << "{\"map\":";
    quote(out, map.entry()->Get_Filename());
    out << ",\"title\":";
    quote(out, map.entry()->Description());
    out << ",\"size\":[" << map.width << ',' << map.height << ']';
}

Field select_map(MultiplayerGameMode& mode, const std::string& requested)
{
    // Inspect a catalog match first. Reading all the maps on every new
    // process is only necessary when choosing a fallback by size.
    Field best;
    for (int i = 0; i < Session.Scenarios.Count(); ++i) {
        auto* map = Session.Scenarios[i];
        if (!map) continue;
        const bool match = requested.empty()
            ? strcasestr(map->Get_Filename(), "dune") || wcsstr(map->Description(), L"Dune Patrol")
            : !strcasecmp(requested.c_str(), map->Get_Filename());
        Field field;
        if (match && inspect(mode, i, field)) return field;
    }
    if (!requested.empty()) return best;
    for (int i = 0; i < Session.Scenarios.Count(); ++i) {
        Field field;
        if (!inspect(mode, i, field)) continue;
        if (best.index < 0 || field.width * field.height < best.width * best.height) best = field;
    }
    return best;
}
} // namespace

void list_maps(std::ostream& out)
{
    auto* mode = MultiplayerGameMode::Get(1);
    out << '[';
    bool comma = false;
    for (int i = 0; mode && i < Session.Scenarios.Count(); ++i) {
        Field field;
        if (!inspect(*mode, i, field)) continue;
        if (comma) out << ',';
        comma = true;
        describe(out, field);
        for (int j = 0; j < 2; ++j)
            out << (j ? ",\"other_spawn\":[" : ",\"spawn\":[") << field.start[j] % 1000 << ','
                << field.start[j] / 1000 << ']';
        out << '}';
    }
    out << ']';
}

bool list_countries(std::ostream& out)
{
    if (!load_countries()) return false;
    out << '[';
    bool comma = false;
    for (int i = 0; i < HouseTypes.Count(); ++i) {
        const auto* country = HouseTypes[i];
        if (!playable(country)) continue;
        if (comma) out << ',';
        comma = true;
        out << "{\"name\":";
        quote(out, country->Name());
        out << ",\"side\":";
        quote(out, Sides[country->Side]->Name());
        out << '}';
    }
    out << ']';
    return true;
}

bool restart_match(int seed, int seat)
{
    const bool paired = seat >= 0;
    const int local = paired ? seat : 0;
    if (Session.Is_In_Game()) Session.Pause();
    TacticalActive = ScenarioActive = false;
    DoList.Init();
    OutList.Init();
    Session.MultiplayerObserver = Session.SawGameCompletion = false;
    PlayerWins = PlayerLoses = PlayerRestarts = PlayerAborts = false;
    GameActive = true;
    SpecialDialog = SDLG_NONE;
    Scen->RandomNumber = Seed = seed;
    NonCriticalRandomNumber = seed;
    // ScenarioClass::Reset leaves Special intact. Read_Scenario copies the
    // lobby settings only *after* constructing the ore spread queues. Start
    // with the constructor defaults every time, or tick 0 consumes a different
    // number of random draws after the first game.
    Scen->Special.Init();
    // Read_Scenario clears the previous battlefield but retains the mounted
    // installation and the two lobby slots. No player saves are involved.
    if (!Read_Scenario(Session.ScenarioFileName)) return fail("could not read the selected scenario");
    if (Frame != 0 || Session.Type != GAME_SKIRMISH || Houses.Count() < 2 || !PlayerPtr ||
        PlayerPtr != Houses[local] || !PlayerPtr->IsPlayerControl || !Houses[0] || !Houses[1] ||
        !Houses[0]->IsHuman || Houses[1]->IsHuman != paired ||
        (!paired && (Houses[1]->Difficulty != DIFF_EASY || Houses[1]->IQ != Rule->MaxIQ)) ||
        PlayerPtr->Is_Ally(Houses[1 - local]) || Scen->HouseIndices[Session.Start] != PlayerPtr->HeapID ||
        bool(Scen->Special.IsFogOfWar) != bool(Session.Options.FogOfWar))
        return fail("unexpected player, opponent, difficulty or fog");
    Keyboard->Clear();
    UserInputLocked = Scen->IsInputLocked;
    TacticalActive = ScenarioActive = true;
    Scen->ElapsedTimer.Start();
    Session.Resume();
    Options.GameSpeed = 0;
    Options.InGameMusic = false;
    return Session.Is_In_Game() || fail("session did not resume");
}

bool start_match(const std::string& map, int seed, bool swap, const std::string& player,
                 const std::string& enemy, const std::string& follow, bool fog, int seat, std::ostream& info)
{
    const bool paired = seat >= 0;
    const int local = paired ? seat : 0;
    if (Session.Is_In_Game() || Session.Players.Count() || seed < 0)
        return fail("expected a fresh session and a non-negative seed");
    Session.Type = GAME_SKIRMISH;
    Session.Read_MultiPlayer_Settings();
    Session.Suspended = false;
    Session.MPGameMode = MultiplayerGameMode::Get(1);
    if (!Session.MPGameMode || !Session.MPGameMode->IsAIAllowed()) return fail("Battle mode unavailable");
    const auto field = select_map(*Session.MPGameMode, map);
    if (field.index < 0) return fail("no matching official two-player Battle map");
    if (!Set_Scenario_Info_From_Index(field.index) || Session.ScenarioMaxPlayers != 2)
        return fail("could not load map information");

    if (!load_countries()) return false;
    const int player_id = country_index(player);
    const int enemy_id = country_index(enemy);
    if (player_id < 0) return fail("invalid --player country, see --list-countries");
    if (enemy_id < 0) return fail("invalid --enemy country, see --list-countries");

    // Init_Rules already loaded the installation's credits, units and checkboxes.
    // Only fill the slots and the fixed settings of the skirmish dialog.
    auto& options = Session.Options;
    options.FUN_0069B540();
    options.MPModeIndex = Session.Skirmish.MPGameMode = Session.MPGameMode->MPModeIndex;
    options.ScenarioIndex = Session.Skirmish.ScenIndex = field.index;
    options.FogOfWar = fog;
    options.HarvTruce = options.CrapEngineers = false;
    options.BridgeDestruction = true;
    Options.GameSpeed = options.GameSpeed;
    Session.NumPlayers = paired ? 2 : 1;
    Session.MaxPlayers = 2;
    options.AIPlayers = paired ? 0 : 1;
    if (!paired) {
        options.AISlots.Difficulties[1] = DIFF_EASY; // GUI:AIHard assigns 0 to the computer.
        options.AISlots.Countries[1] = enemy_id;
        options.AISlots.Colors[1] = 1;
        options.AISlots.Starts[1] = !swap;
        options.AISlots.Allies[1] = -1;
    }
    std::strcpy(Session.Handle, local ? "Peer" : "Bot");
    Session.Set_Side(local ? enemy_id : player_id, true);
    Session.Set_Color(local, true);
    Session.Start = local ? !swap : swap;
    Session.Team = -2;
    // Assign_Houses sorts by colour but uses lobby entry zero for the local
    // view. Both engines therefore run the same houses with their own shroud.
    for (int slot = 0; slot < Session.NumPlayers; ++slot) {
        const int side = slot ^ local;
        auto human = std::make_unique<NodeNameType>();
        if (side) std::memcpy(human->Name, L"Peer", sizeof(L"Peer"));
        else std::memcpy(human->Name, L"Bot", sizeof(L"Bot"));
        human->Set_Country(side ? enemy_id : player_id);
        human->Set_Color(side);
        human->Set_Start(side ? !swap : swap);
        human->Set_Team(Session.Team);
        human->Slot.Time = -1;
        if (!Session.Players.Add(human.get())) return fail("could not add the human slot");
        human.release();
    }
    Session.Assign_Random_Choices();

    Debug_Map = false;
    if (!restart_match(seed, seat)) return false;
    if (country_index(player) != player_id || country_index(enemy) != enemy_id ||
        Houses[0]->Class != HouseTypes[player_id] || Houses[1]->Class != HouseTypes[enemy_id])
        return fail("unexpected participant country");
    const Cell home = Scen->Get_Waypoint_Cell(Session.Start);
    const Cell other = Scen->Get_Waypoint_Cell(!Session.Start);
    if (home == other || !Map.Is_Valid(home) || !Map.Is_Valid(other)) return fail("invalid starting waypoints");

    describe(info, field);
    info << ",\"seed\":" << seed << ",\"spawn\":[" << home.X << ',' << home.Y
         << "],\"other_spawn\":[" << other.X << ',' << other.Y << ']';
    if (paired) info << ",\"seat\":" << local << ",\"self_play\":true,\"difficulty\":null";
    else info << ",\"difficulty\":0";
    info << ",\"player\":";
    quote(info, PlayerPtr->Class->Name());
    info << ",\"enemy\":";
    quote(info, Houses[1 - local]->Class->Name());
    info << ",\"player_side\":";
    quote(info, Sides[PlayerPtr->Class->Side]->Name());
    info << ",\"enemy_side\":";
    quote(info, Sides[Houses[1 - local]->Class->Side]->Name());
    if (!follow.empty()) {
        info << ",\"follow\":";
        quote(info, follow.c_str());
    }
    info << ",\"credits\":" << options.Credits << ",\"unit_count\":" << options.UnitCount
         << ",\"short_game\":" << (options.ShortGame ? "true" : "false")
         << ",\"crates\":" << (options.Goodies ? "true" : "false")
         << ",\"fog\":" << (Scen->Special.IsFogOfWar ? "true" : "false")
         << ",\"fog_interval\":" << (Scen->Special.IsFogOfWar ? int(TICKS_PER_MINUTE * Rule->FogRate) : 0)
         << ",\"ai_triggers\":" << AITriggerTypes.Count() << '}';
    return true;
}
} // namespace ra2::bot
