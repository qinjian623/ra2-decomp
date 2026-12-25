// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include "../ddraw/display_modes.h"
#include "installed_game.h"
#include "input_events.h"
#include "engine_session.h"
#include "settings.h"
#include "../files/file_path.h"
#include "always.h"
#include "globals.h"
#include "_rand.h"
#include "_xmouse.h"
#include "wwmous.h"
#include "campaign.h"
#include "ccini.h"
#include "ccfile.h"
#include "command.h"
#include "_command.h"
#include "conquer.h"
#include "goptions.h"
#include "house.h"
#include "index.h"
#include "mainloop.h"
#include "mainopt.h"
#include "saveload.h"
#include "savever.h"
#include "scenario.h"
#include "session.h"
#include "theme.h"
#include "unit.h"
#include "win.h"
#include "windlg.h"
#include "window.h"

extern KeyboardClass* Keyboard;
extern bool UserInputLocked;
extern CCINIClass RA2MDINI;
void Run_Original_Menu();
void Load_Interface_Art(void);
extern bool DAT_00A8EDDC; // campaign speed control
extern bool (*Message_Intercept_Handler)(MSG&);
void Init_Commands();
bool __fastcall Main_Loop_End();

namespace ra2::game {
namespace {
namespace fs = std::filesystem;
constexpr char quick[] = "quick.sav";

#ifdef __APPLE__
fs::path mac_player()
{
    const char* home = std::getenv("HOME");
    if (!home || *home != '/') return {};
    return fs::path(home)/"Library/Application Support/RA2 Native/Player";
}
#endif

fs::path original_preferences()
{
#ifdef __APPLE__
    const auto player = mac_player();
    return player.empty() ? player : player/"Settings";
#else
    const char* config = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    if (config && *config == '/') return fs::path(config)/"ra2-decomp/original";
    if (home && *home == '/') return fs::path(home)/".config/ra2-decomp/original";
    return {};
#endif
}

// Direct campaign launches use their own quick saves and key bindings.
// Read just the two display settings chosen in the original menu.
bool apply_campaign_display()
{
    const auto folder = original_preferences();
    if (folder.empty()) return true;
    int width, height;
    try {
        files::FileAlias alias((folder/"RA2MD.INI").c_str());
        CCFileClass file(alias.name());
        CCINIClass ini;
        if (!ini.Load(file, false, false)) return true;
        width = ini.Get_Int("Video", "ScreenWidth", 0);
        height = ini.Get_Int("Video", "ScreenHeight", 0);
    } catch (const std::system_error&) {
        return true;
    }
    for (const auto& mode : ddraw::modes) {
        if (width != mode[0] || height != mode[1] || height < 480) continue;
        if (width == Options.ScreenWidth && height == Options.ScreenHeight) return true;
        if (!Change_Display_Mode(width, height)) return false;
        Options.ScreenWidth = width;
        Options.ScreenHeight = height;
        std::printf("ra2: campaign display %dx%d\n", width, height);
        break;
    }
    return true;
}

fs::path campaign_folder(const char* id)
{
    if (!id || !*id || std::strlen(id) > 31 ||
        id[std::strspn(id,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")]) return {};
#ifdef __APPLE__
    const auto root = mac_player();
#else
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path root;
    if (data && *data == '/') root = data;
    else if (home && *home == '/') root = fs::path(home)/".local/share";
#endif
    if (root.empty()) return {};
    std::string key(id);
    for (char& c : key) if (c >= 'a' && c <= 'z') c -= 'a'-'A';
#ifdef __APPLE__
    return root/"Campaigns"/key;
#else
    return root/"ra2-decomp"/"campaigns"/key;
#endif
}

struct SaveFolder {
    bool select(const fs::path& folder)
    {
        std::error_code ec;
        if (folder.empty()) return false;
        fs::create_directories(folder, ec);
        return !ec && fs::is_directory(fs::symlink_status(folder,ec)) &&
            files::set_save_directory(folder.c_str());
    }
    ~SaveFolder() { files::set_save_directory(nullptr); }
};

bool can_restore_quick(CampaignType campaign)
{
    // Get_All clears the running scenario. Reject a quick save from another
    // campaign before calling it, even when both games are GAME_NORMAL.
    SaveVersionInfo info;
    return Get_Savefile_Info(quick, &info) && info.Get_Campaign_Number() == int(campaign) &&
        Can_Load_Game(quick, GAME_NORMAL);
}

enum class Request { none, save, load, quit };
Request request;
unsigned captured;
bool (*previous)(MSG&);
bool campaign_key(MSG& msg)
{
    if (msg.wParam != VK_F1 && msg.wParam != VK_F6 && msg.wParam != VK_F10 && msg.wParam != VK_F12)
        return false;
    // A modifier may be released first. Pair repeats and releases with the
    // consumer of the initial key press, including Alt-modified releases.
    const unsigned bit = 1u << (msg.wParam - VK_F1);
    if (msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP) {
        const bool handled = captured & bit;
        captured &= ~bit;
        return handled;
    }
    if (msg.lParam & (1u << 30)) return captured & bit;
    captured &= ~bit;
    if (msg.message == WM_SYSKEYDOWN || GetKeyState(VK_CONTROL) < 0 ||
        GetKeyState(VK_SHIFT) < 0 || GetKeyState(VK_MENU) < 0 ||
        (msg.wParam == VK_F1 && HotkeyCommands.Is_Present(VK_F1))) return false;

    captured |= bit;
    if (msg.wParam == VK_F12) request = Request::quit;
    else if (request != Request::quit && GameActive && ScenarioActive && TacticalActive &&
             SpecialDialog == SDLG_NONE) {
        if (msg.wParam == VK_F1) {
            if (!UserInputLocked) SpecialDialog = static_cast<SpecialDialogType>(9); // Restate_Mission
        } else request = msg.wParam == VK_F6 ? Request::save : Request::load;
    }
    return true;
}

bool intercept(MSG& msg)
{
    if (msg.hwnd == MainWindow && !g_DialogCount) {
        if (msg.message == WM_CLOSE) {
            request = Request::quit;
            return true;
        }
        if ((msg.message == WM_KEYDOWN || msg.message == WM_KEYUP ||
             msg.message == WM_SYSKEYDOWN || msg.message == WM_SYSKEYUP) && campaign_key(msg)) return true;
    }
    return previous && previous(msg);
}

struct SessionGuard {
    const bool speed_control = DAT_00A8EDDC;
    explicit SessionGuard(bool direct = true)
    {
        Init_Commands();
        window::set_battle_input([] {
            return GameActive && ScenarioActive && TacticalActive && Session.Is_In_Game() &&
                   GameInFocus && !UserInputLocked && SpecialDialog == SDLG_NONE;
        });
        previous = Message_Intercept_Handler;
        if (direct) {
            // The command-line entry has its own speed setting and quick keys.
            DAT_00A8EDDC = true;
            Message_Intercept_Handler = intercept;
        }
        request = Request::none;
        captured = 0;
    }
    ~SessionGuard()
    {
        window::set_battle_input(nullptr);
        Message_Intercept_Handler = previous;
        DAT_00A8EDDC = speed_control;
        if (Session.Is_In_Game()) Session.Pause();
        TacticalActive = ScenarioActive = GameActive = false;
        Clear_Scenario();
        Theme.Free_Themes();
        HotkeyCommands.Clear();
        for (int i=0; i<AllCommands.Count(); ++i) delete AllCommands[i];
        AllCommands.Clear();
    }
};

void notify(const wchar_t* message)
{
    Session.Messages.Add_Message(nullptr,-1,message,Session.Color_Index_To_Scheme(Session.PrefColor),
        TextPrintType(TPF_6PT_GRAD | TPF_USE_GRAD_PAL | TPF_FULLSHADOW),90,false);
}

void init_music()
{
    CCINIClass score;
    CCFileClass themes("THEMEMD.INI");
    if (themes.Is_Available() && score.Load(themes,false,false)) {
        ScoresPresent = true;
        Theme.Init_Themes(score);
        Theme.Scan();
        Options.Set_Score_Volume(Options.ScoreVolume,false);
    }
}

void begin_play()
{
    Keyboard->Clear();
    UserInputLocked = Scen->IsInputLocked;
    SpecialDialog = SDLG_NONE;
    TacticalActive = ScenarioActive = true;
    Scen->ElapsedTimer.Start();
    if (!Session.Is_In_Game()) Session.Resume();
}

int run_campaign(const char* id, bool resume, bool self_test, bool save_test)
{
    const CampaignType campaign = CampaignClass::From_Name(id);
    if (campaign == CAMPAIGN_NONE) {
        std::fprintf(stderr,"ra2: unknown campaign %s. List IDs with --check-install.\n",id);
        return 11;
    }
    // Scenario loading may replace the campaign registry.
    const std::string map_name = Campaigns[campaign]->ScenarioName;
    const char* map = map_name.c_str();
    if (std::strlen(map)<5 || std::strlen(map)>=sizeof(Scen->ScenarioName) ||
        std::strpbrk(map,"/\\:") || strcasecmp(map+std::strlen(map)-4,".map") ||
        !CCFileClass(map).Is_Available(0)) {
        std::fprintf(stderr,"ra2: invalid or missing campaign map for %s\n",id);
        return 11;
    }

    Debug_Map = false;
    Session.Type = GAME_NORMAL;
    SessionGuard session;
    window::report_renderer();
    TrialSettings settings(self_test);
#ifdef __APPLE__
    const unsigned test_frames = campaign_test.frames;
    if (self_test && campaign_test.width) {
        if (!Change_Display_Mode(campaign_test.width, campaign_test.height)) return 1;
        Options.ScreenWidth = campaign_test.width;
        Options.ScreenHeight = campaign_test.height;
    }
#else
    constexpr unsigned test_frames = 120;
#endif
    if (!self_test && !apply_campaign_display()) {
        std::fprintf(stderr,"ra2: could not set the campaign display mode\n");
        return 1;
    }
    prepare_mission_difficulty(self_test);
    if (self_test) ScoresPresent = false;
    else init_music();
    GameActive = true;
    Scen->RandomNumber = Seed = self_test ? 12345 : int(SDL_GetTicks() & 65535);
    NonCriticalRandomNumber = Seed;
    Scen->Campaign = campaign;
    std::strcpy(Scen->ScenarioName,map);
    if (resume) {
        if (!can_restore_quick(campaign) || !Load_Game(quick) || Scen->Campaign != campaign) {
            std::fprintf(stderr,"ra2: no compatible quick save for %s\n",id);
            return 13;
        }
    } else if (!Read_Scenario(map)) {
        std::fprintf(stderr,"ra2: cannot start campaign %s (%s)\n",id,map);
        return 12;
    }
    if (!PlayerPtr || !Houses.Count()) return 12;
    // The retail loop creates a scenario-named save at the first tick.
    // A read-only self-test must not replace a player's automatic save.
    if (self_test) ScenarioClass::WasGameSaved = true;
    settings.restore();
    begin_play();
    Show_Mouse();
    std::printf("ra2: campaign %s (%s) frame %d, houses=%d units=%d infantry=%d buildings=%d triggers=%d themes=%d\n",
        id,Scen->ScenarioName,Frame,Houses.Count(),Units.Count(),Infantry.Count(),Buildings.Count(),
        Triggers.Count(),Theme.Max_Themes());
    std::fflush(stdout);

    const auto before = window::presentations();
    unsigned ticks = 0;
    while (GameActive && request != Request::quit) {
        const auto frame_before = Frame;
        if (Main_Loop() && Main_Loop_End()) break;
        if (request == Request::quit || !MainWindow) break;
        if (SpecialDialog != SDLG_NONE) {
            // The menu may itself load, save, restart or queue an exit.
            request = Request::none;
            Load_Interface_Art();
            Ingame_Menu_Dialog();
            settings.after_menu();
        }
        if (Main_Loop_End() || request == Request::quit || !MainWindow) break;
        const auto action = request;
        request = Request::none;
        if (action == Request::save) {
            const bool ok = Save_Game(quick,L"Campaign quick save",false);
            std::printf("ra2: %s at frame %d\n",ok ? "campaign saved" : "save failed",Frame);
            notify(ok ? L"Game saved" : L"Save failed");
            std::fflush(stdout);
        } else if (action == Request::load) {
            if (!can_restore_quick(campaign)) {
                notify(L"No compatible quick save");
            } else {
                if (!Load_Game(quick) || Scen->Campaign != campaign) return 13;
                settings.restore();
                begin_play();
                std::printf("ra2: campaign restored at frame %d\n",Frame);
                std::fflush(stdout);
                notify(L"Game loaded");
            }
        }
        if (self_test) {
            if (Frame != frame_before) ++ticks;
            if (ticks >= test_frames) break;
        }
    }
    std::printf("ra2: stopped at frame %d, %u presentations\n",Frame,unsigned(window::presentations()-before));
    if (self_test) {
        if (ticks < test_frames || !PlayerPtr || window::presentations() <= before) return 14;
        if (save_test && !resume) {
            if (!Save_Game(quick,L"Campaign test",false) || !can_restore_quick(campaign)) {
                std::fputs("ra2: test save failed\n",stderr);
                return 15;
            }
            std::printf("ra2: test save written at frame %d\n", Frame);
        }
        std::printf("ra2: campaign state %s stage=%d credits=%d flags=",Scen->ScenarioName,
            int(Scen->Stage)+1,int(PlayerPtr->Available_Money()));
        const char* separator = "";
        for (int i = 0; i < SCEN_GLOBAL_COUNT; ++i) {
            if (!Scen->GlobalFlags[i].Value) continue;
            std::printf("%s%d",separator,i);
            separator = ",";
        }
        std::puts("");
    }
    return 0;
}
// Use the same animated dialogs and SDL mouse input as a normal menu session.
// A newly opened SDL window alone does not mean the game is ready for input.
struct MenuTest {
    fs::path profile;
    unsigned step = 0;
    unsigned ticks = 0;
    Uint64 deadline = 0;

    ~MenuTest()
    {
        std::error_code ec;
        if (!profile.empty()) fs::remove_all(profile,ec);
    }

    static void CALLBACK advance(HWND, UINT, UINT_PTR timer, DWORD)
    {
        auto& test = *reinterpret_cast<MenuTest*>(timer);
        if (SDL_GetTicks() > test.deadline) {
            std::fprintf(stderr,"ra2: original menu timed out at step %u in dialog %d\n",
                         test.step,WS_Top_Window_ID());
            std::exit(1);
        }
        if (test.step == 2) return;
        const int id = test.step ? 288 : 226;
        HWND dialog = WS_Find_Dialog(id);
        if (!dialog || WS_Top_Window_ID() != id || !IsWindowVisible(dialog) ||
            !IsWindowEnabled(dialog) || !GetWindowLongPtrA(dialog,DWLP_USER)) return;
        HWND button = GetDlgItem(dialog,test.step ? 1454 : 1006); // Confirm or Quit
        if (!button || !IsWindowVisible(button) || !IsWindowEnabled(button)) return;
        // Display_Dialog clears input during setup. Wait for the next pump tick.
        if (++test.ticks < 2) return;
        RECT bounds{};
        if (!GetWindowRect(button,&bounds)) return;
        POINT point{(bounds.left+bounds.right)/2,(bounds.top+bounds.bottom)/2};
        if (!ScreenToClient(MainWindow,&point) || !events::push_click(point)) return;
        ++test.step;
        test.ticks = 0;
    }

    int run()
    {
        deadline = SDL_GetTicks() + 60000;
        const auto timer = SetTimer(MainWindow,reinterpret_cast<UINT_PTR>(this),50,advance);
        if (!timer) return 1;
        const auto before = window::presentations();
        Run_Original_Menu();
        KillTimer(MainWindow,timer);
        if (step != 2 || WS_Find_Dialog(226) || WS_Find_Dialog(288) ||
            window::presentations() == before || ScoresPresent) {
            std::fprintf(stderr,"ra2: original menu did not quit normally at step %u\n",step);
            return 1;
        }
        std::puts("ra2: original menu self-test OK");
        return 0;
    }
};
} // namespace

bool installed_menu_available()
{
    const auto path = files::selected_spelling((fs::path(files::game_root())/"RA2MD.MIX").string());
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(path,ec));
}

int play_installed_menu(bool self_test, int (*probe)(int), int players)
{
    static MenuTest test;
    if (self_test) {
#ifdef __APPLE__
        // The save directory walker rejects symlinks, including Darwin's /tmp.
        char path[] = "/private/tmp/ra2-menu-XXXXXX";
#else
        char path[] = "/tmp/ra2-menu-XXXXXX";
#endif
        if (!mkdtemp(path)) {
            std::perror("ra2: cannot create temporary menu profile");
            return 1;
        }
        test.profile = path;
        // The engine also uses the registry, independently of RA2MD.INI.
        if (setenv("HOME",path,1) || setenv("XDG_CONFIG_HOME",path,1) ||
            setenv("XDG_DATA_HOME",path,1) || setenv("XDG_CACHE_HOME",path,1) ||
#ifndef __APPLE__
            setenv("SDL_RENDER_DRIVER","software",0) ||
            (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY") &&
                setenv("SDL_VIDEO_DRIVER","dummy",0)) ||
#endif
            setenv("SDL_AUDIO_DRIVER","dummy",1)) {
            std::perror("ra2: cannot isolate the menu test");
            return 1;
        }
    }
    const auto prefs = original_preferences();
#ifdef __APPLE__
    if (prefs.empty()) return 1;
    const auto saves = mac_player()/"Saves";
#else
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path saves;
    if (data && *data == '/') saves = data;
    else if (home && *home == '/') saves = fs::path(home)/".local/share";
    if (prefs.empty() || saves.empty()) return 1;
    saves /= "ra2-decomp/saves";
#endif
    SaveFolder folder;
    std::error_code ec;
    fs::create_directories(prefs,ec);
    if (ec || !folder.select(saves) || !files::set_config_directory(prefs.c_str())) {
        std::fprintf(stderr,"ra2: cannot open the original menu profile or save directory (%s)\n",
                     ec ? ec.message().c_str() : std::strerror(errno));
        return 1;
    }
    struct ConfigGuard {
        ~ConfigGuard() { files::set_config_directory(nullptr); }
    } config_guard;
    return run_installed_engine(!self_test || probe,[self_test,probe,players] {
        Debug_Map = false;
        Session.Type = GAME_NORMAL;
        CCFileClass ini("RA2MD.INI");
        if (ini.Is_Available() && !RA2MDINI.Load(ini,false,false)) {
            std::fprintf(stderr,"ra2: cannot load the original menu preferences\n");
            return 1;
        }
        // Show the engine's full list by default. An explicit INI setting
        // still takes precedence; the original shell size stays 800 x 600.
        Options.AllowHiResModes = true;
        Options.Load_Settings();
        SessionGuard session(false);
        window::report_renderer();
        if (self_test) ScoresPresent = false;
        else init_music();
        Show_Mouse();
        if (self_test) return probe ? probe(players) : test.run();
        std::puts("ra2: starting original menu");
        std::fflush(stdout);
        Run_Original_Menu();
        return 0;
    });
}

bool has_campaign_save(const char* id)
{
    auto folder = campaign_folder(id);
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(fs::symlink_status(folder,ec))) return false;
    const auto path = files::selected_spelling((folder/quick).string());
    return fs::is_regular_file(fs::symlink_status(path,ec));
}

int play_campaign(const char* id, bool resume, bool self_test, const char* test_slot)
{
    const auto folder = test_slot ? fs::path(test_slot) : campaign_folder(id);
    if (folder.empty()) return 64;
    if (test_slot) {
        // A new test run never replaces a player's existing save.
        std::error_code ec;
        if (!self_test || !folder.is_absolute() ||
            (resume ? !fs::is_regular_file(fs::symlink_status(folder/quick,ec))
                    : !fs::create_directory(folder,ec))) {
            std::fputs("ra2: choose a new absolute directory to test saving, or the previous test directory to resume\n",stderr);
            return 64;
        }
    } else if (resume && !has_campaign_save(id)) {
        std::fprintf(stderr,"ra2: no campaign save for %s\n",id);
        return 13;
    }
    SaveFolder saves;
    if (!saves.select(folder)) {
        std::fprintf(stderr,"ra2: cannot open save directory %s\n",folder.c_str());
        return 1;
    }
    if (self_test) {
#ifndef __APPLE__
        setenv("SDL_VIDEO_DRIVER","dummy",1);
        setenv("SDL_RENDER_DRIVER","software",1);
#endif
        setenv("SDL_AUDIO_DRIVER","dummy",1);
    }
    return run_installed_engine(true,[&] { return run_campaign(id,resume,self_test,test_slot != nullptr); });
}
} // namespace ra2::game
