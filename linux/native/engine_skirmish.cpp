// SPDX-License-Identifier: GPL-3.0-or-later
// Only the generated skirmish setup process opens this dialog. Numeric
// selections go to its private directory before we generate the actual match.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "_rules.h"
#include "rules.h"
#include "house.h"
#include "houstype.h"
#include "geometry.h"
#include "ccini.h"
#include "ccfile.h"
#include "../font/localization.h"
#include "skirmish_random.h"
#include "goptions.h"
#include "multiplayer.h"
#include "session.h"
#include "scenario.h"
#include "factory_session.h"
#include "engine_skirmish.h"
#include "settings.h"

extern bool TrialSkirmishDialog;
void Init_Game_Modes();
bool Skirmish_Mode_Dialog();
#ifdef RA2_TEST_ENGINE_MENU
bool exercise_setup_dialog();
#endif

// Only the generated setup reads these choices, from its private working
// directory. Session.Write_MultiPlayer_Settings already recorded the name,
// colours, factions, AI difficulties and options in ConfigINI. Include starts
// and teams for the original rows, so even empty slots stay in place.
extern void (*TrialRestoreSlots)(HWND);
int __fastcall Player_Start_Combo_ID(int seat);
int __fastcall Player_Team_Combo_ID(int seat);
void __fastcall Select_Start_Combo(HWND, int id, int value);
void __fastcall Select_Team_Combo(HWND, int id, int value);

namespace {
bool save_draft(CCFileClass& file)
{
    const auto& slots = Session.Options.AISlots;
    for (int i = 0; i < MAX_PLAYERS; ++i) {
        char key[12];
        std::snprintf(key, sizeof(key), "Seat%d", i);
        const bool active = !i || Session.Skirmish.SlotData[i][0] >= 4;
        const int start = !i ? Session.Start : active ? slots.Starts[i] : -2;
        const int team = !i ? Session.Team : active ? slots.Allies[i] : -2;
        ConfigINI.Put_Int3("TrialDraft", key, start, team, active);
    }
    return ConfigINI.Save(file, false) > 0;
}

void restore_slots(HWND window)
{
    const int limit = RuleINI->Get_Int("Trial", "SlotLimit", 2);
    for (int i = 0; i < limit && i < MAX_PLAYERS; ++i) {
        char key[12];
        std::snprintf(key, sizeof(key), "Seat%d", i);
        int start = -2, team = -2, active = 0;
        ConfigINI.Get_Int3("TrialDraft", key, &start, &team, &active);
        if (!active) continue;
        Select_Start_Combo(window, Player_Start_Combo_ID(i), start >= 0 && start < limit ? start : -2);
        Select_Team_Combo(window, Player_Team_Combo_ID(i), team);
    }
    if (const auto* reason = std::getenv("RA2_TRIAL_MAP_FAILED")) {
        const bool zh = ra2::i18n::chinese();
        const char* message;
        if (!std::strcmp(reason, "write")) {
            message = zh ? "无法写入个人地图目录。已保留原地图。" :
                           "Could not write to the personal maps folder. The original map is still selected.";
        } else {
            message = zh ? "地图不可用。已保留原地图，请换一个种子。" :
                           "The new map is unusable. Kept the previous map. Try a different seed.";
        }
        CreateWindowExA(0, "Static", message, WS_CHILD | WS_VISIBLE | SS_CENTER,
                        34, 421, 564, 48, window, nullptr, nullptr, nullptr);
    }
}
} // namespace

int configure_engine_skirmish(bool test)
{
    ra2::factory::Mission session(true);
    GameActive = false;
    Init_Game_Modes();
    Session.NumPlayers = 1;
    Session.MaxPlayers = 2;
    Session.Options.Bases = true;
    ConfigINI.Put_Int("Skirmish", "GameMode", 1);
    ConfigINI.Put_Int("Skirmish", "ScenIndex", 0);
    ConfigINI.Put_Int("Skirmish", "GameSpeed", 4);
    if (test) ConfigINI.Put_Int("Skirmish", "Credits", 7300);
    else ra2::game::load_skirmish_settings();
    CCFileClass draft("SkirmishDraft.ini");
    const bool resume = draft.Is_Available();
    if (resume) {
        if (!ConfigINI.Load(draft, false) || !ConfigINI.Is_Present("TrialDraft", "Seat0")) return 1;
        if (!std::getenv("RA2_TRIAL_MAP_FAILED")) ConfigINI.Put_Int("Skirmish", "ScenIndex", 0);
    } else if (std::getenv("RA2_TRIAL_SETUP_SHIELDS")) {
        ConfigINI.Put_Bool("Skirmish", "SuperWeaponsAllowed", true);
    }
    Session.Read_MultiPlayer_Settings();
    if (resume) {
        const auto limit = RuleINI->Get_Int("Trial", "SlotLimit", 2);
        if (limit < 2 || limit > MAX_PLAYERS) return 1;
        for (int i = limit; i < MAX_PLAYERS; ++i) Session.Skirmish.SlotData[i][0] = 1;
    }
    if (!Rule->Do_HouseTypes(*RuleINI)) return 1;
    for (int i = 0; i < HouseTypes.Count(); ++i) HouseTypes[i]->Read_INI(*RuleINI);
    auto dialog = Skirmish_Mode_Dialog;
#ifdef RA2_TEST_ENGINE_MENU
    if (test) dialog = exercise_setup_dialog;
#else
    if (test) return 64;
#endif
    TrialRestoreSlots = resume ? restore_slots : nullptr;
    TrialRandomMapDialog = ra2::trial::skirmish_random;
    TrialRandomMapRequested = false;
    TrialSkirmishDialog = true;
    const bool accepted = dialog();
    TrialSkirmishDialog = false;
    TrialRandomMapDialog = nullptr;
    TrialRestoreSlots = nullptr;
    if (TrialRandomMapRequested) return !accepted && save_draft(draft) ? 0 : 1;
    if (!accepted) return test ? 1 : 0;

    const auto& options = Session.Options;
    if (Session.Players.Count() != 1 || !Session.Players[0] || options.AIPlayers < 1 ||
        options.AIPlayers >= MAX_PLAYERS || !Session.MPGameMode || options.MPModeIndex != 1) return 1;
    // The original dialog resolves random sides and colours. Retain random
    // start markers until the engine places houses on the chosen map.
    auto* player = Session.Players[0];
    auto* file = std::fopen("Skirmish.txt", "wb");
    if (!file) return 1;
    std::fprintf(file, "%d %d %d %d %d %d %d %d %d %d\n", options.ScenarioIndex, options.GameSpeed,
                 options.Credits, options.UnitCount, int(options.ShortGame), int(options.Goodies),
                 int(options.MCVRedeploy), int(options.BuildOffAlly), int(options.SWAllowed), options.AIPlayers);
    std::fprintf(file, "%d %d %d %d -1\n", player->Get_Country(), player->Get_Color(),
                 player->Get_Start(), player->Get_Team());
    const auto& ai = options.AISlots;
    for (int i = 1; i < MAX_PLAYERS; ++i) {
        if (ai.Countries[i] < 0) continue;
        std::fprintf(file, "%d %d %d %d %d\n", ai.Countries[i], ai.Colors[i],
                     ai.Starts[i], ai.Allies[i], ai.Difficulties[i]);
    }
    std::fprintf(file, "%s\n", Session.Handle);
    const bool written = !std::ferror(file);
    if (std::fclose(file) != 0 || !written) return 1;
    if (!test && !ra2::game::save_skirmish_settings())
        std::fputs("ra2: skirmish settings apply only to this match, profile is read-only or unavailable\n", stderr);
    return 0;
}

namespace ra2::trial {
bool configured_battle()
{
    return RuleINI && RuleINI->Is_Present("TrialSkirmish", "Limit");
}

int start_point(int seat)
{
    if (!configured_battle() || !Scen || seat < 0 || seat >= Session.MaxPlayers) return seat;
    if (seat < Houses.Count() && Houses[seat] && Houses[seat]->StartingPoint >= 0)
        return Houses[seat]->StartingPoint;
    for (int i = 0; i < MAX_PLAYERS; ++i)
        if (Scen->HouseIndices[i] == seat) return i;
    return seat;
}

int opening_speed()
{
    return RuleINI->Get_Int("TrialSkirmish", "Speed", 4);
}

bool start_slot(int seat, StartSlot& out)
{
    if (seat < 0 || seat >= MAX_PLAYERS) return false;
    const int limit = RuleINI->Get_Int("TrialSkirmish", "Limit", 0);
    char key[16];
    std::snprintf(key, sizeof(key), "Slot%d", seat);
    RuleINI->Get_Int3("TrialSkirmish", key, &out.country, &out.color, &out.start);
    return limit >= Session.MaxPlayers && limit <= MAX_PLAYERS && out.country >= 0 && out.country <= 1 &&
           out.color >= 0 && out.color < MAX_PLAYERS &&
           (out.start == -2 || (out.start >= 0 && out.start < limit));
}
} // namespace ra2::trial
