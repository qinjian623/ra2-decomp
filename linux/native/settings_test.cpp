// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <filesystem>
#include <utility>
#include "game_directory.h"
#include <cstdio>
#include "always.h"
#include "audattr.h"
#include "settings.h"
#include "art_profile.h"
#include "art_roles.h"
#include "panel_shortcuts.h"
#include "keyboard.h"
#include "cd.h"
#include "globals.h"
#include "goptions.h"
#include "session.h"
#include "ini.h"
#include "ccini.h"

extern CCINIClass ConfigINI;
#include "xstraw.h"

int Audio_Init(int);
void Audio_Shutdown();
extern AudioAttribs *AudioScoreAttribs, *AudioSoundAttribs, *AudioVoiceAttribs;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr,"settings:%d %s\n",__LINE__,#test); return 1; } } while (0)

int main(int argc, char** argv)
{
    using namespace ra2::game;
    {
        // Vehicle graphics and tileset loaders reuse one buffer for many
        // sections. Changing its contents must not return the previous row.
        char text[] = "[Type1]\r\nVoxel=yes\r\nN=11\r\n[Type2]\r\nVoxel=no\r\nN=22\r\n";
        BufferStraw data(text, sizeof(text)-1);
        INIClass ini;
        CHECK(ini.Load(data));
        char key[] = "Type1";
        CHECK(ini.Get_Bool(key,"Voxel",false) && ini.Get_Int(key,"N",0) == 11);
        key[4] = '2';
        CHECK(!ini.Get_Bool(key,"Voxel",true) && ini.Get_Int(key,"N",0) == 22);
        key[4] = '3';
        CHECK(ini.Get_Int(key,"N",-1) == -1);
        key[4] = '2';
        CHECK(ini.Get_Int(key,"N",0) == 22);
        CHECK(ini.Clear(key) && ini.Get_Int(key,"N",-1) == -1);
        key[4] = '1';
        CHECK(ini.Get_Int(key,"N",0) == 11);
    }
    if (argc == 4) {
        const std::string mode(argv[1]);
        namespace fs = std::filesystem;
        if (mode == "art-profile") {
            using Status = ArtProfileResult;
            CHECK(ra2::platform::set_game_directory(argv[2]));
            const std::string file(argv[3]);
            if (file == "-") return has_art_profile() ? 1 : 0;
            if (file == "unit" || file == "unit-read" || file == "unit-clear") {
                CCINIClass draft;
                current_art_choices(draft);
                const auto& hub = art_roles[0];
                const auto& post = art_roles[1];
                CHECK(art_choice(draft,hub) == "OUTPOST");
                CHECK(draft.Get_Bool("BuildingShadows","Hub",false));
                if (file == "unit") {
                    CHECK(!has_art_profile() && art_choice(draft,post) == "OLD");
                    CHECK(!set_art_choice(draft,post,"../../BAD") && art_choice(draft,post) == "OLD");
                    CHECK(set_art_choice(draft,post,"Quarters") && art_choice(draft,post) == "Quarters");
                    CHECK(save_art_choices(draft) == Status::saved);
                } else {
                    CHECK(has_art_profile() && art_choice(draft,post) == "Quarters");
                    if (file == "unit-clear") {
                        CHECK(set_art_choice(draft,post,{}) && art_choice(draft,post).empty());
                        CHECK(save_art_choices(draft) == Status::saved);
                        CCINIClass next;
                        current_art_choices(next);
                        CHECK(art_choice(next,hub) == "OUTPOST" && art_choice(next,post).empty());
                        CHECK(set_art_profile("") == Status::saved);
                    }
                }
                CHECK(!draft.Is_Present("BuildingImages","Post") && !draft.Is_Present("Cameos","Post"));
                CHECK(!draft.Is_Present("BuildingBuildups","Post") && !draft.Is_Present("BuildingShadows","Post"));
                CHECK(!draft.Is_Present("Unrelated"));
                return 0;
            }
            if (file == "reset") {
                CHECK(set_art_profile("") == Status::saved && !has_art_profile());
            } else {
                if (file != "read") {
                    const bool bad = fs::path(file).filename() == "bad.ini";
                    CHECK(set_art_profile(file) == (bad ? Status::invalid : fs::path(file).filename() == "readonly.ini" ?
                          Status::unavailable : Status::saved));
                }
                CCINIClass choices;
                CHECK(has_art_profile() && load_art_profile(choices,argv[2]));
                char name[64]{};
                choices.Get_String("UnitArt","Post","",name,sizeof(name));
                CHECK(std::string(name) == "Quarters" && choices.Entry_Count("UnitArt") == 1);
                CHECK(!choices.Get_Bool("BuildingShadows","Post",true));
                CHECK(!choices.Is_Present("Unrelated"));
            }
            return 0;
        }
        CHECK(ra2::platform::set_game_directory("."));
        const auto start = fs::current_path();
        init_menu_directory(mode != "explicit");
        CHECK(fs::current_path() == fs::path(argv[2]));
        if (mode == "select" || mode == "temporary") {
            CHECK(change_menu_directory("relative") == FolderResult::unavailable);
            CHECK(change_menu_directory(std::string(argv[3]) + "/missing") == FolderResult::unavailable);
            CHECK(fs::current_path() == fs::path(argv[2]));
            CHECK(change_menu_directory(argv[3]) ==
                  (mode == "select" ? FolderResult::saved : FolderResult::temporary));
            CHECK(fs::current_path() == fs::path(argv[3]));
        } else if (mode == "forget") {
            CHECK(change_menu_directory("") == FolderResult::saved);
            CHECK(fs::current_path() == start);
        } else CHECK(mode == "explicit" || mode == "restore");
        return 0;
    }
    if (argc != 2) return 64;
    CD::Set_Required_Disk(DISK_LOCAL);
    if (std::string(argv[1]) == "movie") {
        Options.VoiceVolume = 1.f;
        load_movie_volume();
        CHECK(std::abs(Options.VoiceVolume - .6f) < .001f);
        return 0;
    }
    Audio_Init(0);
    struct Audio { ~Audio() { Audio_Shutdown(); } } audio;
    const std::string mode(argv[1]);
    if (mode == "skirmish-write" || mode == "skirmish-read") {
        constexpr char group[] = "Skirmish";
        if (mode == "skirmish-write") {
            ConfigINI.Put_Int(group,"Credits",13600);
            ConfigINI.Put_Int(group,"GameSpeed",3);
            ConfigINI.Put_Int(group,"UnitCount",8);
            ConfigINI.Put_Bool(group,"ShortGame",false);
            ConfigINI.Put_Bool(group,"MCVRepacks",true);
            ConfigINI.Put_Bool(group,"BuildOffAlly",true);
            ConfigINI.Put_Bool(group,"CratesAppear",false);
            ConfigINI.Put_Bool(group,"SuperWeaponsAllowed",true);
            ConfigINI.Put_String(group,"Slot01","2,0,1");
            ConfigINI.Put_Int(group,"ScenIndex",1);
            ConfigINI.Put_String("MultiPlayer","Handle","Temporary player");
            CHECK(save_skirmish_settings());
            // A failed write must leave the previous choices intact.
            ConfigINI.Put_String(group,"Credits","2500x");
            CHECK(!save_skirmish_settings());
            ConfigINI.Put_Int(group,"Credits",20001);
            CHECK(!save_skirmish_settings());
            ConfigINI.Put_Int(group,"Credits",2500);
            ConfigINI.Put_String(group,"ShortGame","invalid");
            CHECK(!save_skirmish_settings());
        } else {
            Options.GameSpeed = 1;
            load_skirmish_settings();
            CHECK(Options.GameSpeed == 1 && ConfigINI.Entry_Count(group) == 8);
            CHECK(ConfigINI.Get_Bool(group,"SuperWeaponsAllowed",false));
            CHECK(!ConfigINI.Is_Present("MultiPlayer","Handle"));
            CHECK(ConfigINI.Get_Int(group,"GameSpeed",-1) == 3);
            CHECK(ConfigINI.Get_Int(group,"Credits",-1) == 13600);
            CHECK(ConfigINI.Get_Int(group,"UnitCount",-1) == 8);
            CHECK(!ConfigINI.Get_Bool(group,"ShortGame",true) && ConfigINI.Get_Bool(group,"MCVRepacks",false));
            CHECK(ConfigINI.Get_Bool(group,"BuildOffAlly",false) && !ConfigINI.Get_Bool(group,"CratesAppear",true));
            ConfigINI.Put_Int(group,"Credits",20000);
            CHECK(!save_skirmish_settings());
        }
        return 0;
    }
    if (mode == "switch") {
        CHECK(ra2::platform::set_game_directory("."));
        init_menu_directory(false);
        auto keys = load_settings(true);
        CHECK(Options.GameSpeed == 6 && Options.ScrollRate == 5 && !Options.ToolTips);
        CHECK(stop_key(keys) == 'K' && Session.IsBridge && Options.ScreenWidth == 1024);
        const auto trial = std::getenv("RA2_TEST_SECOND_FOLDER");
        CHECK(trial && change_menu_directory(trial) == FolderResult::temporary);
        keys = load_settings(true);
        CHECK(Options.GameSpeed == 4 && Options.ScrollRate == 3 && Options.ToolTips);
        CHECK(!stop_key(keys) && keys['K'] == "ToggleRepair" && !Session.IsBridge);
        CHECK(Options.ScreenWidth == 800 && Options.ScreenHeight == 600);
        const auto previous = keys;
        keys['J'] = "StopObject";
        Options.ScreenWidth = 1280;
        Options.ScreenHeight = 720;
        Options.GameSpeed = 2;
        CHECK(!save_settings(keys, previous));
        CHECK(change_menu_directory("") == FolderResult::temporary);
        keys = load_settings(true);
        CHECK(Options.GameSpeed == 2 && Options.ScrollRate == 5 && !Options.ToolTips);
        CHECK(stop_key(keys) == 'J' && Session.IsBridge && Options.ScreenWidth == 1280);
        CHECK(Options.ScreenHeight == 720 && !pending_menu_settings().empty());
        keys = load_settings(true);
        CHECK(Options.GameSpeed == 2 && stop_key(keys) == 'J' && Options.ScreenWidth == 1280);
        return 0;
    }
    if (mode == "installed" || mode == "installed-network" ||
        mode == "edited" || mode == "edited-network" || mode == "edited-explicit") {
        const bool edited = mode.find("edited") == 0;
        const bool network = mode.find("-network") != mode.npos;
        const int difficulty = mode == "edited-explicit" ? 2 : edited ? 0 : 2;
        Options.GameSpeed = 3;
        Options.Difficulty = 1;
        Options.ScreenWidth = 800;
        Options.ScreenHeight = 600;
        if (!network) {
            prepare_mission_difficulty(false);
            CHECK(Options.Difficulty == difficulty && Options.GameSpeed == 3);
        }
        Shortcuts commands({});
        TrialShortcuts base(true, true);
        CHECK(Shortcuts::capture()['D' | 0x200] == "DeployObject");
        if (network) {
            load_network_settings();
            CHECK(Options.GameSpeed == 3 && Options.Difficulty == 1);
        } else {
            TrialSettings settings(false);
            Options.GameSpeed = 0;
            Options.Difficulty = 1;
            Options.ScrollRate = 0;
            Shortcuts::restore({});
            settings.restore();
            CHECK(Options.GameSpeed == (edited ? 4 : 6) && Options.Difficulty == difficulty);
        }
        CHECK(Options.ScreenWidth == 800 && Options.ScreenHeight == 600);
        CHECK(Options.ScrollRate == (edited ? 1 : 5) && bool(Options.ToolTips) == edited);
        CHECK(std::abs(Options.SoundVolume - (edited ? .8 : .3)) < .001);
        CHECK(std::abs(Options.VoiceVolume - (edited ? .4 : .2)) < .001);
        auto keys = Shortcuts::capture();
        CHECK(keys['B' | 0x200] == "DeployObject" && !keys.count('D' | 0x200));
        CHECK(keys['L'] == "ToggleSell" && keys.count(VK_SPACE) && keys.count(VK_DELETE));
        if (edited) {
            CHECK(!stop_key(keys) && keys['K'] == "ToggleRepair");
            CHECK(keys['K' | 0x200] == "GuardObject" && !keys.count('G'));
        } else {
            CHECK(stop_key(keys) == 'K' && keys['G'] == "GuardObject");
        }
        return 0;
    }
    if (mode == "defaults") {
        Shortcuts commands({});
        auto keys = commands.capture();
        CHECK(keys['S'] == "StopObject" && keys['G'] == "GuardObject");
        CHECK(keys['Q'] == "PlanningMode" && keys['X'] == "ScatterObject");
        CHECK(keys['N'] == "NextObject" && keys['N' | 0x100] == "PreviousObject");
        CHECK(keys['U'] == "HealthNav" && keys['Y'] == "VeterancyNav" && keys['T'] == "TypeSelect");
        CHECK(keys['Z'] == "CenterView" && keys['F' | 0x200] == "Follow");
        CHECK(!keys.count('D') && keys['D' | 0x200] == "DeployObject");
        {
            TrialShortcuts base(true, true);
            CHECK(TrialShortcuts::conflict('D') && !TrialShortcuts::conflict('D' | 0x200));
            CHECK(Shortcuts::key_name(Shortcuts::capture(), "DeployObject") == "Ctrl+D");
        }
        // Don't replace an existing assignment when filling in missing trial keys.
        Shortcuts::restore({{'D' | 0x200, "StopObject"}});
        {
            TrialShortcuts base(true, true);
            CHECK(Shortcuts::capture()['D' | 0x200] == "StopObject");
        }
        Shortcuts::restore(keys);
        for (int code : {int('R'), int('M'), VK_F5, VK_F10, VK_F12}) {
            CHECK(TrialShortcuts::conflict(code) && !TrialShortcuts::conflict(code | 0x200));
        }
        auto changed = keys;
        CHECK(keys[VK_F11] == "ScreenCapture");
        changed.erase(VK_F11);
        changed['I'] = "ScreenCapture";
        changed.erase('Q');
        changed['J'] = "PlanningMode";
        changed.erase('D' | 0x200);
        changed.erase('S');
        changed['D'] = "StopObject";
        changed.erase('G');
        changed['A'] = "GuardObject";
        changed.erase('X');
        changed['G'] = "ScatterObject";
        std::swap(changed['T'], changed['U']);
        CHECK(save_settings(changed, keys));
        return 0;
    }
    if (mode == "restored") {
        auto keys = load_settings(true);
        CHECK(keys['J'] == "PlanningMode" && !keys.count('Q'));
        CHECK(keys['I'] == "ScreenCapture" && !keys.count(VK_F11));
        CHECK(!keys.count('D' | 0x200));
        CHECK(keys['D'] == "StopObject" && keys['A'] == "GuardObject");
        Shortcuts commands({});
        const auto defaults = commands.capture();
        CHECK(defaults.at('Q') == "PlanningMode");
        {
            TrialShortcuts base(true, true);
            TrialSettings settings(false);
            auto local = Shortcuts::capture();
            // D and A are base controls. S is free, G has been reassigned.
            CHECK(!local.count('D') && stop_key(local) == 'S');
            CHECK(!local.count('A') && local['G'] == "ScatterObject" && !local.count('X'));
            CHECK(local['T'] == "HealthNav" && local['U'] == "TypeSelect");
            CHECK(!local.count('D' | 0x200)); // explicit clear
            Shortcuts::restore(defaults);
            load_network_settings();
            CHECK(Shortcuts::capture() == local);
        }
        Shortcuts::restore(defaults);
        {
            TrialShortcuts scout(false, false);
            load_network_settings();
            CHECK(Shortcuts::capture() == keys);
        }
        CHECK(save_settings(defaults, keys));
        return 0;
    }
    if (mode == "reset-keys") {
        auto keys = load_settings(true);
        CHECK(keys['Q'] == "PlanningMode" && !keys.count('J'));
        CHECK(keys[VK_F11] == "ScreenCapture" && !keys.count('I'));
        CHECK(keys['D' | 0x200] == "DeployObject");
        // One profile, used offline, in a duel and with an alliance panel.
        constexpr int shift = 0x100, ctrl = 0x200, alt = 0x400;
        auto edited = keys;
        auto rebind = [&](int from, int to) {
            edited[to] = edited.at(from);
            edited.erase(from);
        };
        rebind('S', VK_ADD);
        rebind('G', VK_OEM_MINUS | shift);
        rebind('Q', VK_F3);
        rebind('X', VK_F3 | ctrl);
        rebind('Z', VK_SUBTRACT | alt);
        CHECK(save_settings(edited, keys));
        Shortcuts commands({});
        {
            TrialShortcuts offline(true, true);
            TrialSettings settings(false);
            CHECK(Shortcuts::capture() == edited);
        }
        for (bool diplomacy : {false, true}) {
            Shortcuts::restore(keys);
            TrialShortcuts online(true, true);
            online.use_network_keys(diplomacy);
            load_network_settings();
            for (int key : {VK_ADD, VK_SUBTRACT, VK_OEM_PLUS, VK_OEM_MINUS}) {
                CHECK(TrialShortcuts::conflict(key) && TrialShortcuts::conflict(key | shift));
                CHECK(!TrialShortcuts::conflict(key | ctrl) && !TrialShortcuts::conflict(key | alt));
                CHECK(!TrialShortcuts::conflict(key | shift | ctrl));
            }
            CHECK(bool(TrialShortcuts::conflict(VK_F3)) == diplomacy);
            for (int mod : {shift, ctrl, alt}) CHECK(!TrialShortcuts::conflict(VK_F3 | mod));
            auto local = Shortcuts::capture();
            CHECK(!local.count(VK_ADD) && stop_key(local) == 'S');
            CHECK(!local.count(VK_OEM_MINUS | shift) && local['G'] == "GuardObject");
            CHECK(local[VK_F3 | ctrl] == "ScatterObject" && local[VK_SUBTRACT | alt] == "CenterView");
            CHECK(local[diplomacy ? 'Q' : VK_F3] == "PlanningMode" && !local.count(diplomacy ? VK_F3 : 'Q'));
        }
        CHECK(save_settings(keys, edited));
        return 0;
    }
    if (mode == "network") {
        Shortcuts commands({});
        Options.ScreenWidth = 1280;
        Options.ScreenHeight = 720;
        Options.GameSpeed = 0;
        Options.Difficulty = 2;
        load_network_settings();
        CHECK(Options.ScreenWidth == 1280 && Options.ScreenHeight == 720);
        CHECK(Options.GameSpeed == 0 && Options.Difficulty == 2);
        CHECK(Options.ScrollRate == 1 && Options.ScrollMethod == 2 && !Options.AutoScroll && Options.ToolTips);
        CHECK(std::abs(Options.SoundVolume - .8) < .001 && std::abs(Options.ScoreVolume - .2) < .001);
        CHECK(std::abs(Options.VoiceVolume - .6) < .001);
        CHECK(stop_key(Shortcuts::capture()) == ('J' | 0x200));
        return 0;
    }
    if (mode == "clear-trial") {
        {
            TrialShortcuts normal(true, false);
            CHECK(!TrialShortcuts::conflict(VK_F1));
            {
                TrialShortcuts campaign(true, false, 7, false, true);
                CHECK(TrialShortcuts::conflict(VK_F1));
                CHECK(!TrialShortcuts::conflict(VK_F1 | 0x200));
            }
            CHECK(!TrialShortcuts::conflict(VK_F1));
        }
        Shortcuts commands({});
        TrialSettings settings(false);
        settings.restore();
        auto keys = Shortcuts::capture();
        CHECK(stop_key(keys) == 'U');
        keys.erase('U');
        Shortcuts::restore(keys);
        settings.after_menu();
        return 0;
    }
    if (mode == "trial" || mode == "trial-readonly") {
        Options.Difficulty = 2;
        Options.GameSpeed = 5;
        prepare_mission_difficulty(false);
        CHECK(Options.Difficulty == 1 && Options.GameSpeed == 5);
        Shortcuts commands({});
        Options.ScreenWidth = 800;
        Options.ScreenHeight = 600;
        TrialSettings settings(false);
        settings.restore();
        CHECK(Options.ScreenWidth == 800 && Options.ScreenHeight == 600);
        CHECK(Options.GameSpeed == 1 && Options.ScrollRate == 1 && Options.ScrollMethod == 2 && !Options.AutoScroll && Options.ToolTips);
        CHECK(std::abs(Options.SoundVolume - .8) < .001 && std::abs(Options.ScoreVolume - .2) < .001);
        CHECK(std::abs(Options.VoiceVolume - .6) < .001);
        // The silent mixer has no service thread. Advance one tick after
        // the volume setters queue their target levels.
        AudioAttribsUpdate(AudioScoreAttribs);
        AudioAttribsUpdate(AudioSoundAttribs);
        AudioAttribsUpdate(AudioVoiceAttribs);
        CHECK(AudioAttribsGetVolume(AudioScoreAttribs) == unsigned(.2f * AUDIO_VOLUME_MAX));
        CHECK(AudioAttribsGetVolume(AudioSoundAttribs) == unsigned(.8f * AUDIO_VOLUME_MAX));
        CHECK(AudioAttribsGetVolume(AudioVoiceAttribs) == unsigned(.6f * AUDIO_VOLUME_MAX));
        auto keys = Shortcuts::capture();
        CHECK(Shortcuts::key_name(keys, "StopObject") == "Ctrl+J");
        CHECK(stop_key(keys) == ('J' | 0x200) && !keys.count('K'));
        {
            // Draw the real sidebar controls without changing the live profile.
            using namespace ra2::pixels;
            constexpr int mods = KN_CTRL_BIT | KN_SHIFT_BIT;
            const Bindings custom{{mods | 'K', "ToggleRepair"}, {mods | 'L', "ToggleSell"},
                                  {mods | 'S', "StopObject"}, {mods | 'G', "GuardObject"}};
            const auto repair = panel_key(custom, "ToggleRepair"), sell = panel_key(custom, "ToggleSell");
            CHECK(repair == "Ctrl+Shift+K" && sell == "Ctrl+Shift+L");
            for (bool shields : {false, true}) {
                std::vector<Color> actual(168 * 520), expected(actual.size());
                Canvas c{actual.data(), 168, 168, 520}, ref{expected.data(), 168, 168, 520};
                ra2::factory::Tools tools{shields, repair, sell};
                CHECK(tools.top == 475 && tools.sell() == (shields ? 59 : 86));
                tools.draw(c, 7, "Repair", repair, true);
                tools.draw(c, tools.sell(), "Sell", sell, false);
                if (shields) {
                    tools.draw(c, 111, "Shield", "F", false);
                    ref.literal(14, 489, "Ctrl+", cyan);
                    ref.literal(14, 497, "Shift+K", cyan);
                    ref.literal(66, 489, "Ctrl+", cyan);
                    ref.literal(66, 497, "Shift+L", cyan);
                    ref.literal(118, 494, "F", cyan);
                } else {
                    ref.literal(11, 494, "Ctrl+Shift+K", cyan);
                    ref.literal(90, 494, "Ctrl+Shift+L", cyan);
                }
                CHECK(std::count(expected.begin(), expected.end(), cyan) > 100);
                for (size_t i = 0; i < actual.size(); ++i)
                    CHECK((actual[i] == cyan) == (expected[i] == cyan));
            }
            ra2::factory::Tools tall{true, "Ctrl+Alt+Shift+F11", sell};
            CHECK(tall.top == 467);
            ra2::factory::Tools::Lines lines("Ctrl+Alt+Shift+F11", tall.width());
            CHECK(lines.count == 3 && lines.rows[0] == "Ctrl+Alt" && lines.rows[1] == "+Shift+"
                  && lines.rows[2] == "F11");
            const auto hints = order_hints(custom, 152);
            CHECK(hints.size() == 2 && hints[0].find("Ctrl+Shift+S ") == 0 && hints[1].find("Ctrl+Shift+G ") == 0);
            for (const auto& row : hints) CHECK(hint_width(row) <= 152);
            CHECK(order_hints({{'S', "StopObject"}, {'G', "GuardObject"}}, 152).size() == 1);
            for (char ch : std::string_view("=;'`[]\\!%"))
                CHECK(std::memcmp(glyph(ch), glyph(' '), 7) != 0);
        }
        // Loading a mission changes the active difficulty. Closing the menu
        // and editing the other settings must both leave the profile alone.
        Options.Difficulty = 2;
        settings.after_menu();
        keys.erase('J' | 0x200);
        keys['U'] = "StopObject";
        Shortcuts::restore(keys);
        Options.GameSpeed = 5;
        Options.InGameMusic = false;
        Options.Set_Sound_Volume(.4f, false);
        Options.Set_Score_Volume(.7f, false);
        Options.Set_Voice_Volume(.9f, false);
        settings.after_menu();
        // A change to the drag setting alone must also update the profile.
        Options.ScrollMethod = 1;
        settings.after_menu();
        Options.AutoScroll = true;
        settings.after_menu();
        Shortcuts::restore({});
        Options.ScrollMethod = 0;
        Options.AutoScroll = false;
        Options.GameSpeed = 0;
        Options.InGameMusic = true;
        Options.Set_Voice_Volume(.1f, false);
        settings.restore();
        CHECK(!Options.InGameMusic && Options.GameSpeed == 5 && std::abs(Options.VoiceVolume - .9) < .001);
        CHECK(Options.Get_Scroll_Method() == 1 && Options.AutoScroll);
        CHECK(Shortcuts::capture() == keys);
        AudioAttribsUpdate(AudioVoiceAttribs);
        CHECK(AudioAttribsGetVolume(AudioVoiceAttribs) == unsigned(.9f * AUDIO_VOLUME_MAX));
        return 0;
    }
    auto keys = load_settings(true);
    CHECK(keys.count(VK_ESCAPE) && keys.count(VK_SPACE) && keys.count(VK_DELETE));
    CHECK(Session.IsBridge);
    CHECK(Options.ScreenWidth == 1024 && Options.ScreenHeight == 768);
    if (mode == "read-only-edits") {
        CHECK(stop_key(keys) == ('J' | 0x200));
        CHECK(!save_settings(keys) && pending_menu_settings().empty());
        Options.ScreenWidth = 1280;
        Options.ScreenHeight = 720;
        CHECK(!save_settings(keys) && pending_menu_settings().empty());
        refresh_settings(keys);
        CHECK(Options.ScreenWidth == 1280 && Options.ScreenHeight == 720);
        const auto before = keys;
        keys.erase('J' | 0x200);
        keys.erase('G');
        keys['K' | 0x200] = "GuardObject";
        CHECK(!save_settings(keys, before));
        Options.GameSpeed = 4;
        Options.Difficulty = 0;
        Options.Set_Voice_Volume(.4f, false);
        CHECK(!save_settings(keys));
        refresh_settings(keys);
        CHECK(!stop_key(keys) && Options.GameSpeed == 4 && Options.Difficulty == 0);
        CHECK(std::abs(Options.VoiceVolume - .4) < .001);
        CHECK(!pending_menu_settings().empty());
        std::printf("BEGIN-EDITS\n%sEND-EDITS\n", pending_menu_settings().c_str());
        return 0;
    }
    if (mode == "cleared" || mode == "reset") {
        CHECK(!stop_key(keys));
        { Shortcuts reopen(keys); CHECK(!stop_key(reopen.capture())); }
        if (mode == "reset") {
            Shortcuts defaults({});
            CHECK(save_settings(defaults.capture(), keys));
        }
        return 0;
    }
    if (mode == "clear-menu") {
        CHECK(stop_key(keys) == 'K');
        auto unbound = keys;
        unbound.erase('K');
        CHECK(save_settings(unbound, keys));
        return 0;
    }
    if (mode == "resume") {
        CHECK(Options.Difficulty == 1);
        CHECK(!Options.InGameMusic && Options.GameSpeed == 5 && Options.ScrollRate == 1 && Options.ToolTips);
        CHECK(Options.ScrollMethod == 1 && Options.AutoScroll);
        CHECK(std::abs(Options.SoundVolume - .4) < .001 && std::abs(Options.ScoreVolume - .7) < .001);
        CHECK(std::abs(Options.VoiceVolume - .9) < .001 && stop_key(keys) == 'U');
        return 0;
    }
    if (mode == "save" || mode == "initial") {
        CHECK(Options.GameSpeed == 6 && Options.ScrollMethod == 0);
        Options.ScrollMethod = 3;
        CHECK(Options.Get_Scroll_Method() == 0);
        Options.GameSpeed = 1;
        Options.Set_Score_Volume(.2f, false);
        Options.Set_Voice_Volume(.6f, false);
        CHECK(!Options.ToolTips && Options.ScrollRate == 5 && Options.Difficulty == 2);
        CHECK(std::abs(Options.SoundVolume - .3) < .001);
        CHECK(Options.IsScoreRepeat && !Options.IsScoreShuffle);
        CHECK(stop_key(keys) == 'K');
        keys.erase('K');
        keys['J' | 0x200] = "StopObject";
        Options.ToolTips = true;
        Options.ScrollRate = 1;
        Options.ScrollMethod = 2;
        Options.AutoScroll = false;
        Options.Difficulty = 1;
        Options.Set_Repeat(false);
        Options.Set_Shuffle(true);
        Options.Set_Sound_Volume(.8f, false);
        if (mode == "save") CHECK(save_settings(keys));
        else CHECK(!save_settings(keys));
    } else {
        CHECK(mode == "read" || mode == "readonly");
        CHECK(Options.ToolTips && Options.GameSpeed == 1 && Options.ScrollRate == 1 && Options.Difficulty == 1);
        CHECK(Options.ScrollMethod == 2 && !Options.AutoScroll);
        CHECK(std::abs(Options.SoundVolume - .8) < .001);
        CHECK(!Options.IsScoreRepeat && Options.IsScoreShuffle);
        CHECK(stop_key(keys) == ('J' | 0x200));
        if (mode == "readonly") {
            Options.ToolTips = false;
            CHECK(!save_settings({}));
        }
    }
    return 0;
}
