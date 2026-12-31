// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>
#include <vector>
#include "screen.h"
#include "interface_art.h"
#include "../window/window.h"
#include "check.h"
#include "settings.h"
#include "art_profile.h"
#include "art_dialog.h"
#include "linux_scroll.h"
#include "trial.h"
#include "installed_game.h"
#include "lan_lobby.h"
#include "base_dialog.h"
#include "replay_dialog.h"
#include "mission_examples.h"
#include "file_picker.h"
#include "../files/file_path.h"
#include "save_dialog.h"
#include <filesystem>
#include "network_dialog.h"
#include "connection_port.h"
#include "lan_options.h"
#include "input_events.h"
#include "terrain_view.h"
#include "voxel_view.h"
#include "image_view.h"
#include "landscape.h"
#include "game_archive.h"
#include "catalog.h"
#include "map_generator.h"
#include "../font/menu_text.h"
#include "../font/localization.h"
#include "../audio/options_dialog.h"

#include "globals.h"
#include "goptions.h"
#include "keyboard.h"
#include "msgloop.h"
#include "windlg.h"
#include <commctrl.h>

extern GameOptionsClass TempOptions;
extern KeyboardClass* Keyboard;
namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void End_Dialog(HWND);
int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Register_Control_Classes();
void Display_Dialog(HWND);
}
BOOL CALLBACK Main_Menu_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
BOOL CALLBACK Single_Player_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
BOOL CALLBACK Extras_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
BOOL CALLBACK Main_Options_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Apply_Game_Settings(HWND);
void Restore_Game_Settings(GameOptionsClass const&);
int play_movie(const char*, bool);

namespace {
using namespace ra2::pixels;
using namespace ra2::events;
using ra2::game::NetworkDialog;
using ra2::game::FileKind;
using ra2::audio::Library;
using ra2::audio::OptionsDialog;

struct NetworkPicker {
    std::vector<ra2::game::NetworkSave> rows;
    std::string id, field;

    std::vector<std::string> arguments(const NetworkDialog& network) const
    {
        const unsigned port = network.save_port;
        std::vector<std::string> args{"--load-network-save", id,
            ra2::game::serial_port(port) ? "--serial" : "--port", ra2::game::port_name(port)};
        if (!field.empty()) args.insert(args.end(), {"--battlefield", ra2::game::file_argument(field)});
        network.append_name(args);
        return args;
    }
};

struct Preferences {
    ra2::game::Bindings bindings;
    NetworkDialog network;
    NetworkPicker picker;
    ra2::game::BaseOptions bases, quick_lan;
    bool engineers = false, shields = false, defenses = false, engine_sidebar = false, resume_factory = false;
    bool record_campaign = false, record_example = false;
    std::string map, campaign_file, installed_id, example, external_save, movie, model, image;
    FileKind external = FileKind::none;
    ra2::game::MapGenerator generator;
    std::optional<GameOptionsClass> pending;

    void select_generated_map(const std::string& path)
    {
        map = path;
        bases.players = generator.players;
        if (generator.terrain == ra2::game::MapGenerator::Terrain::islands) {
            // Keep a player's choice of aircraft or ships when changing maps.
            for (auto* setup : {&bases, &quick_lan}) {
                if (setup->air_support || setup->naval_support) continue;
                if (generator.players == 2) setup->naval_support = true;
                else setup->air_support = true;
            }
        }
    }
};

// Dialog and control IDs belong to the original resource templates.
enum class Page { main = 226, single = 256, trials = -1, options = 213, keys = 163, network = 215, movies = 257,
                  maps = 205, saves = 183, files = 297, campaigns = -2, examples = -3, network_saves = -4, installation = -5,
                  models = -6, images = -7, installed = -8,
                  sounds = OptionsDialog::resource };
constexpr int select_campaign = 119, resume_custom = 120, resume_save = 121, generate_map = 122, load_campaign = 17199;
constexpr int model_button = 17259, image_button = 17261;
constexpr int mission_preview = 17260;
constexpr int installed_button = 17275, installed_resume = 17276;
constexpr int engine_skirmish = 128, skirmish_button = 17264;
constexpr int rescan = 17257, reset_folder = 17258;
constexpr int choose_art = 17265, reset_art = 17266, unit_art_button = 17267;
constexpr char invalid_art[] = "Invalid art profile. No changes made.";
constexpr int pick_save = 126, pick_save_button = 17252, network_map = 17254;
constexpr int browse = 123, browse_button = 17250, select_example = 124, example_button = 17251;
constexpr int waiting = -1, back = 18, leave = 6, accept = 100, fight = 102, opponent = 103;
constexpr int map_production = 104, map_skirmish = 105, map_duel = 106, scout = 107;
constexpr int map_computer = 108, map_host = 109, map_join = 110;
constexpr int base_host = 111, base_join = 112;
constexpr int record_game = 17187, choose_blue = 17188;
constexpr int train_engineers = 17191, plant_shields = 17192, resume_factory = 17193;
constexpr int original_sidebar = 17194, build_sentry = 17218, custom_mission = 118;
constexpr int map_bases = 113, campaign = 114, campaign_resume = 115, flight = 116, naval = 117;
struct MenuAction {
    int button, choice;
    const char* caption;
    const char* argument = nullptr;
    const char* role = nullptr;
};
constexpr MenuAction trial_actions[] = {
    {1672, 8, "Solo trial", nullptr}, {1673, 9, "Vs. computer", "--skirmish"},
    {1401, 11, "Host scouts", "--host"}, {1674, 10, "Join scouts", "--join"},
    {1675, opponent, "Factory trial", "--production"}, {1676, scout, "Base vs. AI", "--base-battle"},
    {1677, base_host, "Host bases", "--base-battle", "--host"},
    {1678, base_join, "Join bases", "--base-battle", "--join"},
    {1692, flight, "Flight trial", "--flight"}, {1693, naval, "Naval trial", "--naval"},
    {skirmish_button, engine_skirmish, "Engine skirmish", "--engine-skirmish"}
};
constexpr MenuAction map_actions[] = {
    {1411, fight, "Test battle"}, {1412, map_production, "Production"},
    {1413, map_skirmish, "Skirmish"}, {1414, map_duel, "LAN Duel"},
    {1415, map_computer, "Scout vs. AI", "--skirmish"},
    {1416, map_host, "Host scouts", "--host"}, {1417, map_join, "Join scouts", "--join"},
    {1418, map_bases, "Base vs. AI", "--base-battle"},
    {1419, base_host, "Host bases", "--base-battle", "--host"},
    {1420, base_join, "Join bases", "--base-battle", "--join"},
    {1421, custom_mission, "Custom mission", "--scenario"},
    {skirmish_button, engine_skirmish, "Engine skirmish", "--engine-skirmish"}
};
bool media_files(Page page)
{
    return page == Page::files || page == Page::models || page == Page::images;
}

std::string& media_path(Preferences& options, Page page)
{
    return page == Page::images ? options.image : page == Page::models ? options.model : options.movie;
}

struct List {
    int control, open;
    const char* title;
    const char* action;
};
List file_list(Page page)
{
    switch (page) {
    case Page::maps: return {1363, 1733, "Map files", "View terrain"};
    case Page::saves: return {1317, 1039, "Save files", "Load / check"};
    case Page::network_saves: return {1317, 1039, "LAN saves", "Load"};
    case Page::installation: return {1860, 1861, "Game files", "Change folder"};
    case Page::files: return {1860, 1861, "Movies", "Play movie"};
    case Page::models: return {1860, 1861, "Voxel models", "View model"};
    case Page::images: return {1860, 1861, "Images", "View image"};
    case Page::installed: return {1860, 1861, "Original campaigns", "Start campaign"};
    case Page::campaigns: return {1860, 1861, "Custom campaigns", "Start campaign"};
    case Page::examples: return {1860, 1861, "Example missions", "Start mission"};
    default: return {};
    }
}

INT_PTR CALLBACK single_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_COMMAND) {
        const int id = LOWORD(w);
        if (id == record_game || id == resume_factory) {
            if (SendDlgItemMessageA(hwnd,id,BM_GETCHECK,0,0) == BST_CHECKED) {
                auto other = GetDlgItem(hwnd, id == record_game ? resume_factory : record_game);
                if (other) SendMessageA(other,BM_SETCHECK,BST_UNCHECKED,0);
            }
            return TRUE;
        }
        if (id == choose_blue || id == train_engineers || id == plant_shields || id == build_sentry || id == original_sidebar) return TRUE;
    }
    if (msg == WM_COMMAND && LOWORD(w) >= 1675) {
        if (LOWORD(w) == installed_button && HIWORD(w) == BN_CLICKED) {
            if (auto* choice = reinterpret_cast<int*>(GetWindowLongA(hwnd, DWL_USER))) *choice = installed_button;
            return TRUE;
        }
        if (LOWORD(w) == example_button) {
            if (auto* choice = reinterpret_cast<int*>(GetWindowLongA(hwnd, DWL_USER))) *choice = select_example;
            return TRUE;
        }
        if (LOWORD(w) == 1690 || LOWORD(w) == 1691 || LOWORD(w) == 1694) {
            if (auto* choice = reinterpret_cast<int*>(GetWindowLongA(hwnd, DWL_USER)))
                *choice = LOWORD(w) == 1694 ? select_campaign : LOWORD(w) == 1690 ? campaign : campaign_resume;
            return TRUE;
        }
        for (const auto& action : trial_actions) {
            if (action.button != LOWORD(w)) continue;
            if (auto* choice = reinterpret_cast<int*>(GetWindowLongA(hwnd, DWL_USER))) *choice = action.choice;
            return TRUE;
        }
    }
    return Single_Player_Dialog_Proc(hwnd, msg, w, l);
}

void update_preview(HWND hwnd)
{
    auto resume = GetDlgItem(hwnd, installed_resume);
    const auto list = GetDlgItem(hwnd, file_list(resume ? Page::installed : Page::maps).control);
    const auto row = SendMessageA(list, LB_GETCURSEL, 0, 0);
    if (resume) EnableWindow(resume, row >= 0 && SendMessageA(list, LB_GETITEMDATA, row, 0) == 1);
    const auto preview = GetDlgItem(hwnd, mission_preview);
    if (!preview) return;
    SendMessageA(preview, LB_RESETCONTENT, 0, 0);
    auto* files = reinterpret_cast<const ra2::game::Entries*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    if (!files || row < 0 || std::size_t(row) >= files->size()) return;
    const auto& entry = (*files)[row];
    const auto& text = !entry.briefing.empty() ? entry.briefing : entry.path.empty() ? entry.label : entry.path;
    RECT rect{};
    if (!GetClientRect(preview, &rect)) return;
    // Measure with the same font as other controls, including CJK fallback.
    std::string_view rest(text);
    while (!rest.empty()) {
        const std::string line(ra2::window::take_line(rest, rect.right - 12));
        SendMessageA(preview, LB_ADDSTRING, 0, LPARAM(line.c_str()));
    }
}

void update_browse(HWND hwnd)
{
    HWND list = GetDlgItem(hwnd, file_list(Page::saves).control);
    auto row = SendMessageA(list, LB_GETCURSEL, 0, 0);
    EnableWindow(GetDlgItem(hwnd, browse_button), row >= 0 && SendMessageA(list, LB_GETITEMDATA, row, 0) > 0);
    if (auto label = GetDlgItem(hwnd, network_map)) {
        auto* picker = reinterpret_cast<NetworkPicker*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        if (!picker || row < 0 || std::size_t(row) >= picker->rows.size()) return;
        const auto& slot = picker->rows[row];
        // A replacement belongs to exactly one save. The LAN page's
        // battlefield selection is independent and must not leak into it.
        if (picker->id != slot.id || slot.map.empty()) picker->field.clear();
        picker->id = slot.id;
        auto name = picker->field.empty() ? slot.map : std::filesystem::path(picker->field).filename().string();
        SetWindowTextA(label, slot.river ? ra2::i18n::translate("Alder Crossing") :
                              name.empty() ? "Built-in battlefield" : name.c_str());
    }
}

INT_PTR CALLBACK file_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (auto rc = OwnerDraw::Default_Dialog_Proc(hwnd, msg, w, l)) return rc;
    if (msg != WM_COMMAND) return FALSE;
    auto* choice = reinterpret_cast<int*>(GetWindowLongA(hwnd, DWL_USER));
    if (!choice) return FALSE;
    const auto list = file_list(Page(WS_Top_Window_ID()));
    if (LOWORD(w) == 1670 || LOWORD(w) == 1472) *choice = back;
    else if ((LOWORD(w) == rescan || LOWORD(w) == reset_folder ||
              LOWORD(w) == choose_art || LOWORD(w) == reset_art || LOWORD(w) == unit_art_button) && HIWORD(w) == BN_CLICKED &&
             IsWindowEnabled(GetDlgItem(hwnd, LOWORD(w))))
        *choice = LOWORD(w);
    else if (LOWORD(w) == installed_resume && HIWORD(w) == BN_CLICKED &&
             IsWindowEnabled(GetDlgItem(hwnd, installed_resume))) *choice = installed_resume;
    else if (LOWORD(w) == load_campaign && HIWORD(w) == BN_CLICKED) *choice = resume_custom;
    else if (LOWORD(w) == browse_button && HIWORD(w) == BN_CLICKED) *choice = browse;
    else if (LOWORD(w) == pick_save_button && HIWORD(w) == BN_CLICKED) *choice = pick_save;
    else if (LOWORD(w) == file_list(Page::saves).control && HIWORD(w) == LBN_SELCHANGE) update_browse(hwnd);
    else if (HIWORD(w) == LBN_SELCHANGE && (LOWORD(w) == file_list(Page::maps).control ||
             (LOWORD(w) == file_list(Page::installed).control && GetDlgItem(hwnd, installed_resume)))) update_preview(hwnd);
    else if (LOWORD(w) == list.open || LOWORD(w) == IDOK ||
             (LOWORD(w) == list.control && HIWORD(w) == LBN_DBLCLK)) {
        if ((GetDlgItem(hwnd, network_map) || GetDlgItem(hwnd, rescan)) && LOWORD(w) != list.open) return TRUE;
        if (IsWindowEnabled(GetDlgItem(hwnd, list.open))) *choice = accept;
    } else if (list.control == 1363 && HIWORD(w) == BN_CLICKED) {
        if (LOWORD(w) == ra2::game::MapGenerator::button) { *choice = generate_map; return TRUE; }
        for (auto action : map_actions) {
            if (LOWORD(w) != action.button) continue;
            *choice = action.choice;
            return TRUE;
        }
        return FALSE;
    } else return FALSE;
    return TRUE;
}

INT_PTR CALLBACK media_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_COMMAND && (LOWORD(w) == model_button || LOWORD(w) == image_button) && HIWORD(w) == BN_CLICKED) {
        if (auto* choice = reinterpret_cast<int*>(GetWindowLongA(hwnd, DWL_USER))) *choice = LOWORD(w);
        return TRUE;
    }
    return Extras_Dialog_Proc(hwnd,msg,w,l);
}

DLGPROC procedure(Page page)
{
    switch (page) {
    case Page::main: return DLGPROC(Main_Menu_Dialog_Proc);
    case Page::single: case Page::trials: return single_proc;
    case Page::movies: return media_proc;
    case Page::options: return DLGPROC(Main_Options_Dialog_Proc);
    case Page::keys: return ra2::game::Shortcuts::process;
    case Page::network: return NetworkDialog::process;
    case Page::sounds: return OptionsDialog::process;
    default: return file_proc;
    }
}

void background(Canvas canvas, Page page, bool report)
{
    canvas.box(0,0,800,600,dark);
    if (page == Page::main && ra2::game::draw_menu_background(canvas,report)) return;
    if ((page == Page::single || page == Page::installed) && ra2::game::draw_menu_background(canvas,report)) {
        // Leave the original backdrop visible through the left-hand panel.
        for (int y = 0; y < canvas.height; ++y)
            for (int x = 0; x < std::min(624,canvas.width); ++x) {
                auto& p = canvas.pixels[y * canvas.pitch + x];
                p = ((p & 0xe79c) >> 2) + ((dark & 0xf7de) >> 1);
            }
    }
    canvas.box(624,0,176,600,rgb(0x121f2b));
    canvas.box(624,0,1,600,border);
    canvas.box(639,page == Page::trials ? 50 : 138,156,3,cyan);
    if (page == Page::network) {
        NetworkDialog::background(canvas);
        return;
    }
    if (page == Page::options || page == Page::keys || page == Page::sounds || file_list(page).control) return;
    canvas.box(42,67,53,5,cyan);
    canvas.label(42,91,"LINUX",cyan,2);
    canvas.label(42,130,page == Page::trials ? "GAME TRIALS" :
                           page == Page::single ? "SINGLE PLAYER" : "NATIVE MENU",paper,6);
    if (page == Page::trials) canvas.label(42,193,"TRIAL OPTIONS",cyan,2);
    else if (page == Page::single) canvas.label(42,202,"PLAY AN ORIGINAL MISSION",cyan,2);
    else canvas.label(42,202,"ENGINE TEST / 800 X 600",muted);
    canvas.box(42,254,510,1,border);
    auto hint = [&](int y, const char* title, const char* text) {
        canvas.label(42,y,title,paper);
        canvas.label(42,y+25,text,muted,1);
    };
    if (page == Page::main) {
        hint(285,"SINGLE PLAYER","CAMPAIGNS / SKIRMISHES / LOAD GAME");
        hint(355,"MEDIA","AUDIO / MOVIES / REPLAYS / MODELS / IMAGES");
        hint(425,"OPTIONS","SAVE DISPLAY AND KEYBOARD SETTINGS FOR THIS USER");
        hint(495,"NETWORK","HOST OR JOIN A LAN GAME FOR 2 TO 8 PLAYERS");
    } else if (page == Page::single) {
        hint(285,"Original campaigns","F6 SAVE   F10 LOAD   F12 RETURN TO MENU");
        hint(355,"LOAD GAME","RESUME A TRIAL OR CHECK AN ORIGINAL SAVE");
        hint(425,"MAP FILES","VIEW TERRAIN OR FIGHT FROM THE PLAYER START POINTS");
        hint(495,"PRODUCTION / SKIRMISH","BUILD A BASE OR PLAY AGAINST THE COMPUTER");
    } else if (page == Page::trials) {
        hint(285,"FLIGHT / NAVAL TRIALS","8 AIRFIELD OR SHIPYARD / 9 AIRCRAFT OR BOAT / 0 HOVERCRAFT");
        hint(355,"BASE BATTLE","D DEPLOYS THE YARD / A SELECTS YOUR ARMY / TAB SWITCHES BASES");
        hint(425,"TWO PLAYERS","HOST AS RED AND JOIN AS BLUE / UDP 43317");
        hint(495,"F6 SAVE DISK   F10 LOAD DISK","F12 RETURNS TO THIS MENU");
    } else {
        hint(280,"AUDIO","LISTEN TO MUSIC / EVA VOICES / SOUND EFFECTS");
        hint(338,"PLAY MOVIES","SELECT A BIK OR VQA FILE AND PRESS PLAY");
        hint(396,"REPLAYS","PLAY RECORDED TRIALS / SPACE TO PAUSE");
        hint(454,"VOXEL MODELS","VIEW VXL FILES AND HVA ANIMATIONS");
        hint(512,"IMAGES","VIEW SHP FRAMES AND PCX IMAGES");
    }
}

// Keep additional controls aligned with the resource template.
HWND next_button(HWND dialog, int previous, int last, int id, const char* label)
{
    RECT a{}, b{};
    if (!GetWindowRect(GetDlgItem(dialog, previous), &a) ||
        !GetWindowRect(GetDlgItem(dialog, last), &b)) return nullptr;
    POINT xy{b.left, previous == last ? b.bottom + 7 : 2*b.top - a.top};
    if (!ScreenToClient(dialog, &xy)) return nullptr;
    return CreateWindowExA(0, "Button", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                           xy.x, xy.y, b.right-b.left, b.bottom-b.top, dialog, HMENU(id), ProgramInstance, nullptr);
}

void check_resolution()
{
    if (!ra2::game::trial_resolution(Options.ScreenWidth, Options.ScreenHeight)) {
        Options.ScreenWidth = 800;
        Options.ScreenHeight = 600;
    }
}

void populate_resolutions(HWND dialog)
{
    Options.AllowHiResModes = true;
    SendMessageA(dialog, 0x497, 0, 0);
    HWND list = GetDlgItem(dialog, 1773);
    // Keep the engine's item data. It indexes the original, unfiltered mode array.
    for (const auto& mode : ra2::ddraw::modes) {
        if (ra2::game::trial_resolution(mode[0], mode[1])) continue;
        char text[64];
        std::snprintf(text, sizeof(text), "%d x %d x 16", mode[0], mode[1]);
        const auto row = SendMessageA(list, CB_FINDSTRINGEXACT, -1, LPARAM(text));
        if (row >= 0) SendMessageA(list, CB_DELETESTRING, row, 0);
    }
}

// The main template has a free column beside Difficulty. Align its new
// speed slider with Scroll Rate and use the in-game slider direction.
bool add_game_speed(HWND dialog)
{
    RECT scroll{}, difficulty{}, faster{};
    if (!GetWindowRect(GetDlgItem(dialog, 1322), &scroll) ||
        !GetWindowRect(GetDlgItem(dialog, 1295), &difficulty) ||
        !GetWindowRect(GetDlgItem(dialog, 1650), &faster)) return false;
    POINT p{scroll.left, difficulty.top};
    if (!ScreenToClient(dialog, &p)) return false;
    const auto common = WS_CHILD | WS_VISIBLE;
    int top = p.y + faster.top - scroll.top, h = faster.bottom - faster.top;
    if (!CreateWindowExA(0, "Static", "GUI:GameSpeed", common | SS_CENTERIMAGE, p.x, top,
                         faster.left - scroll.left, h, dialog, HMENU(-1), ProgramInstance, nullptr) ||
        !CreateWindowExA(0, "Static", "GUI:Faster", common | SS_CENTERIMAGE | SS_RIGHT,
                         p.x + faster.left - scroll.left, top, faster.right - faster.left, h,
                         dialog, HMENU(1649), ProgramInstance, nullptr)) return false;
    HWND slider = CreateWindowExA(0, "msctls_trackbar32", "", common | WS_TABSTOP | TBS_NOTICKS,
                                 p.x, p.y, scroll.right - scroll.left, scroll.bottom - scroll.top,
                                 dialog, HMENU(1321), ProgramInstance, nullptr);
    if (!slider) return false;
    SendMessageA(slider, TBM_SETRANGE, TRUE, MAKELONG(0, 6));
    SendMessageA(slider, TBM_SETPOS, TRUE, 6 - Options.GameSpeed);
    return true;
}

constexpr int trial_status = 17185;
struct Dialog {
    Page page;
    int result = waiting;
    HWND handle;
    ra2::game::Entries files;
    std::size_t trial_count = 0;
    std::unique_ptr<ra2::game::Shortcuts> shortcuts;
    std::unique_ptr<OptionsDialog> audio_options;
    bool applied = false;
    Dialog(Page page, const std::string& status, ra2::game::Packages& packages,
           Preferences& options, bool custom_art, bool testing) : page(page)
    {
        if (page == Page::options) {
            TempOptions = Options;
            if (options.pending) {
                Restore_Game_Settings(*options.pending);
                options.pending.reset();
            }
        }
        if (page == Page::keys) shortcuts = std::make_unique<ra2::game::Shortcuts>(options.bindings);
        const bool installation = page == Page::installation;
        const bool installed = page == Page::installed;
        const bool use_files = page == Page::campaigns || page == Page::examples ||
                               installation || installed || media_files(page);
        const bool lan = page == Page::network_saves;
        const auto resource = page == Page::trials ? Page::single : use_files ? Page::files : lan ? Page::saves : page;
        handle = OwnerDraw::Begin_Dialog(int(resource), procedure(page), 0);
        if (!handle) return;
        SetWindowLongA(handle, DWL_USER, LONG(&result));
        auto disable = [&](int id) { EnableWindow(GetDlgItem(handle, id), FALSE); };
        auto label = [&](int id, const char* text) { SetDlgItemTextA(handle, id, text); };
        if (page == Page::main) {
            label(1668, "Game files");
            EnableWindow(GetDlgItem(handle, 1668), TRUE);
            label(1670, "Media");
            label(1821, "Linux");
        } else if (page == Page::single) {
            if (!CreateWindowExA(0, "Button", "Original campaigns", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                 380, 191, 202, 37, handle, HMENU(installed_button), ProgramInstance, nullptr)) return;
            label(1672, "Test battle");
            label(1673, "Load game");
            label(1401, "Map files");
            next_button(handle, 1673, 1401, 1674, "Production");
            next_button(handle, 1401, 1674, 1675, "Skirmish trial");
            next_button(handle, 1674, 1675, 1676, "Game trials");
            next_button(handle, 1675, 1676, 1690, "Training campaign");
            next_button(handle, 1676, 1690, 1691, "Resume campaign");
            if (!next_button(handle, 1690, 1691, 1694, "Custom campaigns")) return;
            if (!CreateWindowExA(0, "Button", "Example missions", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                 350, 541, 202, 31, handle, HMENU(example_button), ProgramInstance, nullptr)) return;
            // Leave the template's Back button in place below all three campaigns.
            int y = 458;
            for (int id : {1690,1691,1694}) {
                if (!MoveWindow(GetDlgItem(handle,id),638,y,162,30,FALSE)) return;
                y += 34;
            }
        } else if (page == Page::trials) {
            label(1684, "Game trials");
            auto factory_option = [&](int id, int x, int w, const char* caption, bool selected) {
                auto toggle = CreateWindowExA(0, "Button", caption,
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                    x, 220, w, 25, handle, HMENU(id), ProgramInstance, nullptr);
                if (!toggle) return false;
                SendMessageA(toggle, BM_SETCHECK, selected ? BST_CHECKED : BST_UNCHECKED, 0);
                return true;
            };
            if (!factory_option(train_engineers,42,124,"Engineers (8)",options.engineers) ||
                !factory_option(plant_shields,166,100,"Shield (F)",options.shields) ||
                !factory_option(build_sentry,266,81,"Sentry",options.defenses) ||
                !factory_option(original_sidebar,347,123,"Game sidebar",options.engine_sidebar) ||
                !factory_option(resume_factory,470,151,"Resume F6 save",
                                options.resume_factory && !options.bases.record)) return;
            label(1670, "Back");
            int previous = 1673, top = 1672;
            for (std::size_t i = 0; i < std::size(trial_actions); ++i) {
                const auto& action = trial_actions[i];
                if (i < 3) label(action.button, action.caption);
                else {
                    // The last three actions go above the template buttons.
                    if (action.choice == flight || action.choice == naval || action.choice == engine_skirmish) {
                        if (!next_button(handle,previous,top,action.button,action.caption)) return;
                        previous = top;
                        top = action.button;
                    } else if (!next_button(handle,trial_actions[i-2].button,trial_actions[i-1].button,
                                            action.button,action.caption)) return;
                }
            }
        } else if (page == Page::movies) {
            label(1684, "Media");
            label(1677, "Audio");
            label(1679, "Replays");
            if (!next_button(handle,1678,1679,model_button,"Voxel models") ||
                !next_button(handle,1679,model_button,image_button,"Images")) return;
        } else if (page == Page::options) {
            populate_resolutions(handle);
            if (!add_game_speed(handle)) std::fputs("ra2: could not add the game speed control\n", stderr);
            if (!ra2::game::add_scroll_method(handle, 357, 361, 180, Options.Get_Scroll_Method(), Options.AutoScroll))
                std::fputs("ra2: could not add the scroll method control\n", stderr);
            label(1670, "Apply");
            next_button(handle, 1486, 1485, IDCANCEL, "Cancel");
        } else if (page == Page::network) {
            if (!options.network.populate(handle, ra2::game::maps(packages))) {
                result = back;
                return;
            }
            if (!status.empty()) label(NetworkDialog::prompt, status.c_str());
        } else if (page == Page::keys) {
            SetWindowLongPtrA(handle, GWLP_USERDATA, LONG_PTR(shortcuts.get()));
            label(1670, "Apply");
            label(1232, "Reset");
            SendMessageA(handle, 0x497, 0, 0);
        }
        auto list = file_list(page);
        if (list.control) {
            if (page == Page::maps) {
                files = ra2::game::maps(packages);
                if (!options.generator.populate(handle)) return;
                // Fit the viewer and map actions above Cancel.
                HWND open = GetDlgItem(handle, list.open);
                RECT r{};
                if (!GetWindowRect(open, &r)) return;
                POINT p{r.left, r.top};
                if (!ScreenToClient(handle, &p)) return;
                const int top = p.y - 46;
                if (!MoveWindow(open, p.x, top, r.right-r.left, 30, FALSE)) return;
                int y = top;
                for (auto action : map_actions) {
                    if (action.choice == engine_skirmish) {
                        // Keep the selected file's setup next to Browse.
                        if (!CreateWindowExA(0, "Button", action.caption,
                                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                             456, 475, 132, 29, handle, HMENU(action.button), ProgramInstance, nullptr))
                            return;
                        continue;
                    }
                    y += 34;
                    if (!CreateWindowExA(0, "Button", action.caption, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                         p.x, y, r.right-r.left, 30, handle, HMENU(action.button), ProgramInstance, nullptr))
                        return;
                }
            }
            if (lan) {
                for (const auto& slot : options.picker.rows)
                    files.push_back({slot.id, slot.label, slot.map.empty() ? FileKind::none : FileKind::field});
                if (!CreateWindowExA(0, "Static", "", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                     32, 477, 560, 32, handle, HMENU(network_map), ProgramInstance, nullptr)) return;
                SetWindowLongPtrA(handle, GWLP_USERDATA, LONG_PTR(&options.picker));
                MoveWindow(GetDlgItem(handle, list.control), 32, 114, 560, 350, FALSE);
                MoveWindow(GetDlgItem(handle, 1036), 32, 66, 560, 40, FALSE);
            } else if (page == Page::saves) {
                files = ra2::game::trial_saves();
                trial_count = files.size();
                for (auto& entry : ra2::game::saves()) {
                    entry.label = "[.sav]    " + entry.label;
                    files.push_back(std::move(entry));
                }
                if (!CreateWindowExA(0, "Button", "Browse .sav files", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     638, 290, 156, 37, handle, HMENU(pick_save_button), ProgramInstance, nullptr)) return;
                MoveWindow(GetDlgItem(handle, list.control), 32, 114, 560, 370, FALSE);
                MoveWindow(GetDlgItem(handle, 1036), 32, 66, 560, 40, FALSE);
            }
            if (installation) {
                files = ra2::game::game_files();
                if (!next_button(handle, list.open, list.open, rescan, "Rescan files") ||
                    !next_button(handle, list.open, rescan, reset_folder, "Reset folder") ||
                    !next_button(handle, rescan, reset_folder, choose_art, "Choose art INI") ||
                    !next_button(handle, reset_folder, choose_art, reset_art, "Reset art") ||
                    !next_button(handle, choose_art, reset_art, unit_art_button, "Unit graphics")) return;
                if (!custom_art) disable(reset_art);
                MoveWindow(GetDlgItem(handle, 1036), 32, 48, 560, 36, FALSE);
                MoveWindow(GetDlgItem(handle, list.control), 32, 92, 560, 414, FALSE);
                SendDlgItemMessageA(handle, list.control, LB_SETITEMHEIGHT, 0, 24);
                MoveWindow(GetDlgItem(handle, 1685), 32, 534, 560, 34, FALSE);
            }
            if (media_files(page)) {
                if (page == Page::images) files = ra2::game::images(packages);
                else if (page == Page::models) files = ra2::game::models();
                else files = ra2::game::movies(packages);
                if (!next_button(handle,list.open,list.open,browse_button,"Browse files")) return;
                const auto& selected = media_path(options, page);
                const auto path = std::filesystem::path(selected);
                if (path.is_absolute() && std::none_of(files.begin(), files.end(),
                        [&](const auto& item) { return item.path == selected; }))
                    files.insert(files.begin(), {selected, path.filename().string()});
            }
            if (page == Page::examples) {
                for (const auto& sample : ra2::game::examples) {
                    std::string text = ra2::i18n::translate(sample.title);
                    text += "    /    ";
                    text += ra2::i18n::translate(sample.objective);
                    files.push_back({sample.id, text});
                }
                std::string river = ra2::i18n::translate("Alder Crossing");
                river += "    /    ";
                river += ra2::i18n::translate("Cut and repair the bridge in a base battle");
                files.push_back({"river", river});
                if (!next_button(handle,list.open,list.open,load_campaign,"Resume F6 save")) return;
            }
            if (installed) {
                files = ra2::game::installed_campaigns(packages);
                if (!MoveWindow(GetDlgItem(handle, list.open), 638, 193, 156, 37, FALSE) ||
                    !next_button(handle,list.open,list.open,installed_resume,"Resume F6 save") ||
                    !MoveWindow(GetDlgItem(handle, list.control), 32, 124, 560, 380, FALSE) ||
                    !MoveWindow(GetDlgItem(handle, 1036), 32, 66, 560, 40, FALSE) ||
                    !MoveWindow(GetDlgItem(handle, 1685), 32, 538, 560, 32, FALSE)) return;
            }
            if (page == Page::campaigns) {
                files = ra2::game::custom_campaigns();
                files.insert(files.begin(), {"", ra2::i18n::translate("Three missions / Crossing")});
                if (!next_button(handle,list.open,list.open,load_campaign,"Resume F6 save")) return;
            }
            if (page == Page::maps || page == Page::campaigns || page == Page::saves || lan) {
                const bool saves = page == Page::saves || lan;
                if (!CreateWindowExA(0, "Button", saves ? "Locate original" : "Browse files",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     saves ? 638 : 456, saves ? 245 : 442, saves ? 156 : 132, saves ? 37 : 31,
                                     handle, HMENU(browse_button), ProgramInstance, nullptr)) return;
                if (!saves) {
                    const auto& path = page == Page::maps ? options.map : options.campaign_file;
                    auto name = std::filesystem::path(path);
                    if (name.is_absolute() && std::none_of(files.begin(), files.end(),
                            [&](const auto& item) { return item.path == path; }))
                        files.insert(files.begin(), {path, name.filename().string()});
                }
            }
            label(1684, list.title);
            if (lan) {
                const auto port = options.network.save_port;
                const auto connection = (ra2::game::serial_port(port) ? "" : "UDP ") + ra2::game::port_name(port);
                const auto heading = connection + "    " +
                    ra2::i18n::translate("Set addresses and port on the previous page");
                label(1036, heading.c_str());
            } else if (installation) label(1036, ra2::files::game_root().c_str());
            else if (installed) label(1036, "Choose campaign");
            else label(1036, page == Page::saves ? "Resume a trial or inspect an original .sav file" : list.title);
            label(list.open, list.action);
            auto box = GetDlgItem(handle, list.control);
            if (page == Page::maps) {
                for (auto& file : files) {
                    for (const char* prefix : {"Campaign / ", "Mission / "}) {
                        if (file.label.rfind(prefix, 0) == 0)
                            file.label.replace(0, std::strlen(prefix), ra2::i18n::translate(prefix));
                    }
                }
                files.insert(files.begin(), {"", ra2::i18n::translate("[Test] Built-in field")});
            }
            int selected = 0;
            for (auto& entry : files) {
                bool saved = false;
                if (installed) {
                    // Menu self-tests never inspect the player's quicksaves.
                    const char* saved_id = testing ? std::getenv("RA2_TEST_INSTALLED_CAMPAIGN") : nullptr;
                    saved = testing ? saved_id && entry.path == saved_id : ra2::game::has_campaign_save(entry.path.c_str());
                    if (saved) entry.label.insert(0,"[F6]    ");
                }
                auto row = SendMessageA(box, LB_ADDSTRING, 0, LPARAM(entry.label.c_str()));
                if (row >= 0 && installed) SendMessageA(box, LB_SETITEMDATA, row, saved);
                if (row >= 0 && (page == Page::saves || lan))
                    SendMessageA(box, LB_SETITEMDATA, row, LPARAM(entry.original));
                if (row >= 0 && ((page == Page::maps && options.map == entry.path) ||
                                 (media_files(page) && media_path(options, page) == entry.path) ||
                                 (lan && options.picker.id == entry.path) ||
                                 (page == Page::examples && options.example == entry.path) ||
                                 (installed && options.installed_id == entry.path) ||
                                 (page == Page::campaigns && options.campaign_file == entry.path))) selected = row;
            }
            if (files.empty()) {
                disable(list.open);
                SendMessageA(box, LB_ADDSTRING, 0, LPARAM(ra2::i18n::translate(
                    installed ? "No playable campaigns in this folder." :
                    lan ? "No LAN saves for this connection" : "No files in the game directory")));
            } else {
                SendMessageA(box, LB_SETCURSEL, selected, 0);
            }
        }
        if ((page == Page::maps || installed) && std::any_of(files.begin(), files.end(),
                [](const auto& item) { return !item.briefing.empty(); })) {
            const auto box = GetDlgItem(handle, list.control);
            // Use the full width between the two margins, keeping the
            // original map tools and the action buttons on the right.
            constexpr POINT p{32, 124};
            constexpr int width = 560, preview_height = 112;
            const int height = installed ? 380 : 299;
            SetWindowLongA(box, GWL_STYLE, GetWindowLongA(box, GWL_STYLE) | LBS_NOTIFY);
            if (!MoveWindow(box, p.x, p.y, width, height - preview_height - 6, FALSE)) return;
            auto preview = CreateWindowExA(0, "ListBox", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL,
                    p.x, p.y + height - preview_height, width, preview_height,
                    handle, HMENU(mission_preview), ProgramInstance, nullptr);
            if (!preview) return;
            SendMessageA(preview, LB_SETITEMHEIGHT, 0, 22);
            SetWindowLongPtrA(handle, GWLP_USERDATA, LONG_PTR(&files));
        }
        if (installed || page == Page::maps) update_preview(handle);
        if (page == Page::saves || lan) update_browse(handle);
        if (lan) NetworkDialog::tab_order(handle, {list.control, list.open, browse_button, 1670});
        const bool campaign_page = page == Page::single || page == Page::campaigns;
        if (campaign_page || page == Page::examples || page == Page::trials || page == Page::maps) {
            const bool selected = campaign_page ? options.record_campaign :
                                  page == Page::examples ? options.record_example : options.bases.record;
            const int x = page == Page::maps ? 171 : use_files ? 120 : 42;
            const int y = page == Page::maps ? 444 : use_files ? 450 : 544;
            auto toggle = CreateWindowExA(0, "Button", campaign_page ? "Record new campaigns" : "Record game",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                x, y, 282, 25, handle, HMENU(record_game), ProgramInstance, nullptr);
            if (!toggle) return;
            SendMessageA(toggle, BM_SETCHECK, selected ? BST_CHECKED : BST_UNCHECKED, 0);
            EnableWindow(toggle, ra2::game::recording_available());
        }
        if (page == Page::trials || page == Page::maps) {
            auto side = CreateWindowExA(0, "Button", "Play as blue vs. AI",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                page == Page::trials ? 335 : 171, page == Page::trials ? 544 : 475,
                245, 25, handle, HMENU(choose_blue), ProgramInstance, nullptr);
            if (!side) return;
            SendMessageA(side, BM_SETCHECK, options.bases.play_blue ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        const char* hint = custom_art ? "Using a custom art profile for this folder." :
                           installed && files.empty() ? "Choose the expansion folder under Game files." :
                           installed ? "F6 SAVE   F10 LOAD   F12 RETURN TO MENU" :
                           installation ? "Checking selected files only. Trials need no game files." :
                           lan ? "Choose the same F6 save" :
                           page == Page::maps ? "Ore 0 still leaves a few deposits. Esc to return." :
                           page == Page::saves ? "Moved the file? Locate the original to resume." :
                           page == Page::examples ? "F1 for mission orders. In Alder Crossing, D deploys your base." :
                           page == Page::campaigns ? "Press Enter after a win to advance." :
                           "Esc to return";
        if (installation || installed || page == Page::maps || (!status.empty() && (page == Page::trials || use_files ||
                                page == Page::single || page == Page::movies || page == Page::saves || lan))) {
            // 1685 is also the engine's hover tip. A mouse move on window
            // restore must not replace the launch error with an empty tip.
            auto line = GetDlgItem(handle, 1685);
            SetWindowLongA(line, GWL_ID, trial_status);
            SetWindowTextA(line, status.empty() ? hint : status.c_str());
        } else label(1685, status.empty() ? hint : status.c_str());
        if (page == Page::sounds) {
            audio_options = std::make_unique<OptionsDialog>();
            if (!audio_options->populate(handle)) {
                result = back;
                return;
            }
        }
        OwnerDraw::Display_Dialog(handle);
        if (list.control) SetFocus(GetDlgItem(handle, list.control));
    }
    ~Dialog() { audio_options.reset(); if (handle) OwnerDraw::End_Dialog(handle); }

    bool click(int id)
    {
        auto item = GetDlgItem(handle, id);
        RECT rect{};
        if (!item || !IsWindowEnabled(item) || !GetClientRect(item, &rect)) return false;
        POINT middle{rect.right/2, rect.bottom/2};
        return ClientToScreen(item, &middle) && ScreenToClient(MainWindow, &middle) && push_click(middle);
    }

    int run(int button, std::string& file)
    {
        if (!handle || !ra2::window::repaint()) return -1;
        if (button == IDCANCEL && media_files(page)) {
            if (!push_key(SDL_SCANCODE_ESCAPE)) return -1;
        } else if (button && !click(button)) return -1;
        const auto start = SDL_GetTicks();
        while (MainWindow && IsWindowVisible(handle) && result == waiting) {
            Windows_Message_Handler();
            if (audio_options) audio_options->poll();
            else if (auto* audio = Library::current()) audio->poll();
            if (button && SDL_GetTicks() - start > 2000) return -1;
            if (result == waiting) Sleep(8);
        }
        if (!MainWindow) return leave;
        if (result == waiting) result = page == Page::main ? leave : back;
        if (page == Page::options && result == IDCANCEL) return back;
        if (page == Page::options && (result == 0x5cb || result == 1485 || result == 1486)) {
            Apply_Game_Settings(handle);
            Options.ScrollMethod = ra2::game::scroll_method(handle, Options.Get_Scroll_Method());
            Options.AutoScroll = ra2::game::edge_scroll(handle, Options.AutoScroll);
            if (HWND rate = GetDlgItem(handle, 1321))
                Options.GameSpeed = 6 - SendMessageA(rate, TBM_GETPOS, 0, 0);
            applied = result == 0x5cb;
            if (applied) result = back;
        }
        if (audio_options) applied = audio_options->applied;
        if (result == browse && files.empty() && media_files(page)) return browse;
        if (result == accept || result == installed_resume || result == resume_custom || result == browse ||
            (page == Page::maps && result != back && result != leave)) {
            auto index = SendDlgItemMessageA(handle, file_list(page).control, LB_GETCURSEL, 0, 0);
            if (index < 0 || std::size_t(index) >= files.size()) return back;
            if (page == Page::network_saves) update_browse(handle);
            file = files[index].path;
            if (std::size_t(index) < trial_count && result != browse) return resume_save;
        }
        return result;
    }
};

#ifdef RA2_TEST_LAN_MENU
#include "network_menu_test.h"
#endif

int navigate(ra2::game::Packages& packages, Preferences& options, Page page,
             std::string& file, const std::string& status, int button)
{
    ra2::game::Screen video(800,600);
    if (!video.draw([&](Canvas canvas) { background(canvas, page, button != 0); })) return -1;
    // Exercise both button states without reading the user's stored profile.
    const bool custom_art = page == Page::installation &&
        (button ? button == reset_art : ra2::game::has_art_profile());
    Dialog dialog(page, status, packages, options, custom_art, button != 0);
    if (page == Page::main && dialog.handle)
        ra2::game::install_menu_buttons(dialog.handle, button != 0);
    if (button && !status.empty()) {
        SendMessageA(dialog.handle, WM_NCHITTEST, 0, MAKELPARAM(240, 160));
        auto line = GetDlgItem(dialog.handle, trial_status);
        char text[256]{};
        if (!line || !IsWindowVisible(line) || !GetWindowTextA(line, text, sizeof(text)) || text != status)
            return -1;
    }
    if (button == choose_art && page == Page::installation) {
        if (IsWindowEnabled(GetDlgItem(dialog.handle, reset_art))) return -1;
        RECT last{};
        for (int id : {1861, rescan, reset_folder, choose_art, reset_art, unit_art_button, 1670}) {
            const auto item = GetDlgItem(dialog.handle, id);
            RECT rect{};
            if (!item || !IsWindowVisible(item) || !GetWindowRect(item, &rect) ||
                (id != 1861 && rect.top < last.bottom)) return -1;
            last = rect;
        }
    }
    if (button == image_button && page == Page::movies) {
        RECT last{};
        for (int id : {1677, 1678, 1679, model_button, image_button, 1670}) {
            const auto item = GetDlgItem(dialog.handle, id);
            RECT rect{};
            if (!item || !IsWindowVisible(item) || !GetWindowRect(item, &rect) ||
                (id != 1677 && rect.top < last.bottom)) return -1;
            last = rect;
        }
    }
    if (button && page == Page::installed) {
        const auto list = file_list(page);
        const auto open = GetDlgItem(dialog.handle, list.open);
        const auto resume = GetDlgItem(dialog.handle, installed_resume);
        const auto box = GetDlgItem(dialog.handle, list.control);
        if (!open || !resume || !box || GetDlgItem(dialog.handle, record_game) ||
            GetDlgItem(dialog.handle, browse_button)) return -1;
        if (dialog.files.empty() && (IsWindowEnabled(open) || IsWindowEnabled(resume))) return -1;
        if (button != 1670) {
            // Two IDs can have the same opening map and the same title.
            // Only the second synthetic campaign has a quicksave.
            if (dialog.files.size() != 2 || !IsWindowEnabled(open) ||
                dialog.files[1].label.rfind("[F6]    ", 0) != 0) return -1;
            if (button == list.open) {
                if (SendMessageA(box, LB_GETCURSEL, 0, 0) != 0 || IsWindowEnabled(resume) ||
                    !push_key(SDL_SCANCODE_DOWN)) return -1;
                Windows_Message_Handler();
            }
            if (SendMessageA(box, LB_GETCURSEL, 0, 0) != 1 || !IsWindowEnabled(resume)) return -1;
            if (const char* briefing = std::getenv("RA2_TEST_MAP_BRIEFING")) {
                if (!GetDlgItem(dialog.handle, mission_preview) || dialog.files[1].briefing != briefing) return -1;
            }
        }
    }
    if (button && page == Page::maps) {
        using Generator = ra2::game::MapGenerator;
        const auto box = GetDlgItem(dialog.handle, Generator::terrain_box);
        const auto size = GetDlgItem(dialog.handle, Generator::size_box);
        const auto ore = GetDlgItem(dialog.handle, Generator::ore_box);
        if (!box || SendMessageA(box, CB_GETCOUNT, 0, 0) != 3 ||
            SendMessageA(box, CB_GETCURSEL, 0, 0) != int(options.generator.terrain)) return -1;
        Generator shown;
        shown.read(dialog.handle);
        if (!size || !ore || SendMessageA(size, CB_GETCOUNT, 0, 0) != 4 ||
            shown.size != options.generator.size || shown.ore_density != options.generator.ore_density ||
            shown.seed != options.generator.seed || shown.players != options.generator.players) return -1;
        if (button == browse_button) {
            if (const char* expected = std::getenv("RA2_TEST_MAP_BRIEFING")) {
                const auto preview = GetDlgItem(dialog.handle, mission_preview);
                const auto match = std::find_if(dialog.files.begin(), dialog.files.end(),
                    [&](const auto& item) { return item.briefing == expected; });
                if (!preview || match == dialog.files.end() || match == dialog.files.begin()) return -1;
                SendDlgItemMessageA(dialog.handle, file_list(page).control, LB_SETCURSEL,
                                    match - dialog.files.begin() - 1, 0);
                if (!push_key(SDL_SCANCODE_DOWN)) return -1;
                Windows_Message_Handler();
                const int length = SendMessageA(preview, LB_GETTEXTLEN, 0, 0);
                if (length <= 0 || length > 1024) return -1;
                std::string first(length + 1, 0);
                if (SendMessageA(preview, LB_GETTEXT, 0, LPARAM(first.data())) != length ||
                    std::strcmp(first.c_str(), expected) || !push_key(SDL_SCANCODE_HOME)) return -1;
                Windows_Message_Handler();
                if (SendDlgItemMessageA(dialog.handle, file_list(page).control, LB_GETCURSEL, 0, 0) != 0)
                    return -1;
            }
            SetDlgItemTextA(dialog.handle, 17222, "113");
            if (SendMessageA(box, CB_SETCURSEL, int(Generator::Terrain::islands), 0) != 2) return -1;
            // Check names and generator arguments without creating maps in the
            // user's directory. Defaults must still find previously made maps.
            std::string name;
            std::vector<std::string> flags;
            shown.read(dialog.handle);
            if (shown.export_options(name, flags) || name != "Field-2P-113-Islands.map" ||
                flags != std::vector<std::string>{"--players","2","--seed","113","--islands"}) return -1;
            // The size list opens upwards, over the checkboxes. Click its
            // final row and make sure the map list keeps the original entry.
            if (!dialog.click(Generator::size_box)) return -1;
            Windows_Message_Handler();
            RECT field{}, drop{};
            if (!GetWindowRect(size, &field) || !SendMessageA(size,CB_GETDROPPEDSTATE,0,0) ||
                !SendMessageA(size,CB_GETDROPPEDCONTROLRECT,0,LPARAM(&drop)) || drop.top >= field.top) return -1;
            POINT last{(field.left + field.right)/2, field.top-8};
            if (!ScreenToClient(MainWindow,&last) || !push_click(last)) return -1;
            Windows_Message_Handler();
            if (SendMessageA(size,CB_GETCURSEL,0,0) != int(Generator::Size::Huge) ||
                SendDlgItemMessageA(dialog.handle,file_list(page).control,LB_GETCURSEL,0,0) != 0 ||
                !dialog.click(Generator::ore_box)) return -1;
            Windows_Message_Handler();
            SendMessageA(ore,EM_SETSEL,0,-1);
            if (GetFocus() != ore || !push_key(SDL_SCANCODE_0)) return -1;
            Windows_Message_Handler();
            shown.read(dialog.handle);
            if (shown.ore_density != "0" || shown.export_options(name, flags) ||
                name != "Field-2P-113-Islands-Huge-Ore0.map" ||
                flags != std::vector<std::string>{"--players","2","--seed","113","--islands",
                                                   "--map-size","huge","--ore-density","0"}) return -1;
            shown.size = Generator::Size::Small;
            shown.ore_density = "100";
            if (shown.export_options(name, flags) || name != "Field-2P-113-Islands-Ore100.map" ||
                flags != std::vector<std::string>{"--players","2","--seed","113","--islands",
                                                   "--ore-density","100"}) return -1;
            shown.ore_density = "101";
            if (!shown.export_options(name, flags)) return -1;
            shown.terrain = Generator::Terrain::lake;
            shown.size = Generator::Size::Medium;
            shown.ore_density = "040";
            if (shown.export_options(name, flags) || name != "Field-2P-113-Lake-Medium.map" ||
                flags != std::vector<std::string>{"--players","2","--seed","113","--lake",
                                                   "--map-size","medium"}) return -1;
            shown.terrain = Generator::Terrain::land;
            shown.size = Generator::Size::Large;
            if (shown.export_options(name, flags) || name != "Field-2P-113-Large.map" ||
                flags != std::vector<std::string>{"--players","2","--seed","113","--map-size","large"}) return -1;
        }
        if (button == 1733 && (options.generator.terrain != Generator::Terrain::islands ||
                               options.generator.seed != "113" || options.generator.size != Generator::Size::Huge ||
                               options.generator.ore_density != "0")) return -1;
    }
    if (button && page == Page::network &&
        (!dialog.handle || !options.network.exercise(dialog.handle, button))) return -1;
    if (button && page == Page::network_saves) {
        const bool serial = ra2::game::serial_port(options.network.save_port);
        const auto list = file_list(page);
        auto locate = GetDlgItem(dialog.handle, browse_button);
        const std::size_t old = serial ? 1 : 2;
        const auto& rows = options.picker.rows;
        const std::string marker = ra2::i18n::translate("Previous");
        if (!locate || dialog.files.size() != old + 1 || rows.size() != old + 1 ||
            rows[old].id != "previous-" + rows[old-1].id ||
            dialog.files[old].label.rfind(marker,0) != 0 || dialog.files[old-1].label.rfind(marker,0) == 0 ||
            dialog.files[old].label.find("1234567890") == std::string::npos) return -1;
        if (button == browse_button) {
            char current_name[128]{};
            GetDlgItemTextA(dialog.handle, network_map, current_name, sizeof(current_name));
            if (!rows.front().river || !rows.front().map.empty() ||
                std::string(current_name) != ra2::i18n::translate("Alder Crossing") ||
                IsWindowEnabled(locate) || !push_key(SDL_SCANCODE_DOWN)) return -1;
            Windows_Message_Handler();
            if (!IsWindowEnabled(locate) || options.picker.id != rows[old-1].id) return -1;
            // The replacement chosen for the current copy must not follow
            // a switch to its predecessor, even when the map names match.
            options.picker.field = "/old/River.zip:Lake.map";
            if (!push_key(SDL_SCANCODE_DOWN)) return -1;
            Windows_Message_Handler();
            char text[128]{};
            GetDlgItemTextA(dialog.handle, network_map, text, sizeof(text));
            if (!IsWindowEnabled(locate) || std::string(text) != "River.zip:Lake.map" ||
                options.picker.id != rows[old].id || !options.picker.field.empty()) return -1;
            SendMessageA(dialog.handle, WM_COMMAND, MAKEWPARAM(list.control, LBN_DBLCLK),
                         LPARAM(GetDlgItem(dialog.handle, list.control)));
            if (dialog.result != waiting) return -1;
        } else if (button == list.open) {
            if (serial) {
                if (!push_key(SDL_SCANCODE_DOWN)) return -1;
                Windows_Message_Handler();
            }
            if (options.picker.id != rows[old].id || bool(IsWindowEnabled(locate)) == serial ||
                SendDlgItemMessageA(dialog.handle,list.control,LB_GETCURSEL,0,0) != int(old)) return -1;
        } else if (button == 1670) {
            if (!push_key(SDL_SCANCODE_UP)) return -1;
            Windows_Message_Handler();
            if (options.picker.id != rows[old-1].id || !options.picker.field.empty()) return -1;
            if (!serial) {
                if (!push_key(SDL_SCANCODE_UP)) return -1;
                Windows_Message_Handler();
                if (IsWindowEnabled(locate) || options.picker.id != "host") return -1;
            }
        }
    }
    if (button && page == Page::keys && (!dialog.handle || !dialog.shortcuts->exercise(dialog.handle))) {
        std::fprintf(stderr, "ra2: failed to assign keyboard shortcut\n");
        return -1;
    }
    if (button == IDCANCEL && page == Page::options) {
        if (!dialog.handle || !dialog.click(1538)) return -1;
        if (ra2::game::edge_scroll(dialog.handle, true) || !dialog.click(ra2::game::edge_scroll_id) ||
            ra2::game::scroll_method(dialog.handle, -1) != 2 ||
            SendDlgItemMessageA(dialog.handle, ra2::game::scroll_method_id, CB_SETCURSEL, 1, 0) != 1) return -1;
        SendDlgItemMessageA(dialog.handle, 1321, TBM_SETPOS, TRUE, 0);
        Windows_Message_Handler();
    }
    if (button == 1670 && page == Page::options) {
        bool before = Options.ToolTips;
        if (!dialog.handle || !GetDlgItem(dialog.handle, 1321) ||
            SendDlgItemMessageA(dialog.handle, 1321, TBM_GETPOS, 0, 0) != 6 - Options.GameSpeed ||
            !dialog.click(1538)) return -1;
        if (ra2::game::edge_scroll(dialog.handle, !Options.AutoScroll) != Options.AutoScroll) return -1;
        if (Options.AutoScroll && !dialog.click(ra2::game::edge_scroll_id)) return -1;
        if (ra2::game::scroll_method(dialog.handle, -1) != Options.Get_Scroll_Method() ||
            SendDlgItemMessageA(dialog.handle, ra2::game::scroll_method_id, CB_SETCURSEL, 2, 0) != 2) return -1;
        SendDlgItemMessageA(dialog.handle, 1321, TBM_SETPOS, TRUE, 5);
        Windows_Message_Handler();
        HWND modes = GetDlgItem(dialog.handle, 1773);
        const auto row = SendMessageA(modes, CB_FINDSTRINGEXACT, -1, LPARAM("1280 x 720 x 16"));
        if (row < 0 || SendMessageA(modes, CB_GETCOUNT, 0, 0) != 15 ||
            SendMessageA(modes, CB_SETCURSEL, row, 0) != row) return -1;
        SendMessageA(dialog.handle, WM_COMMAND, MAKEWPARAM(1773, CBN_SELCHANGE), LPARAM(modes));
        if (Options.ScreenWidth != 1280 || Options.ScreenHeight != 720 ||
            (SendDlgItemMessageA(dialog.handle, 1538, BM_GETCHECK, 0, 0) == BST_CHECKED) == before)
            return -1;
    }
    const bool campaign_page = page == Page::single || page == Page::campaigns;
    if (button && (campaign_page || page == Page::examples || page == Page::trials || page == Page::maps)) {
        for (int id : {record_game, choose_blue, train_engineers, plant_shields, build_sentry, original_sidebar, resume_factory}) {
            if ((campaign_page || page == Page::examples) && id != record_game) continue;
            if (page != Page::trials && id != record_game && id != choose_blue) continue;
            HWND toggle = GetDlgItem(dialog.handle, id);
            if (!toggle || !IsWindowVisible(toggle)) return -1;
            if (id == record_game && !IsWindowEnabled(toggle)) continue;
            const bool before = SendMessageA(toggle,BM_GETCHECK,0,0) == BST_CHECKED;
            if (!dialog.click(id)) return -1;
            Windows_Message_Handler();
            if ((SendMessageA(toggle, BM_GETCHECK, 0, 0) == BST_CHECKED) == before) return -1;
        }
    }
#ifdef RA2_TEST_LAN_MENU
    if (network_test.port && !network_test.input(dialog, options.network, status, button)) {
        std::fprintf(stderr, "ra2: LAN menu step %d failed: %s\n", int(network_test.stage), status.c_str());
        return -1;
    }
#endif
    int rc = dialog.run(button, file);
    if (page == Page::maps) options.generator.read(dialog.handle);
    if (page == Page::installed) {
        const auto row = SendDlgItemMessageA(dialog.handle, file_list(page).control, LB_GETCURSEL, 0, 0);
        if (row >= 0 && std::size_t(row) < dialog.files.size()) options.installed_id = dialog.files[row].path;
    }
    if (rc == browse && page == Page::saves) {
        auto index = SendDlgItemMessageA(dialog.handle, file_list(page).control, LB_GETCURSEL, 0, 0);
        if (index < 0 || std::size_t(index) >= dialog.trial_count) return back;
        options.external = dialog.files[index].original;
    }
    if (page == Page::options && (rc == 1485 || rc == 1486)) {
        // Applying a shortcut or entering a match must not save edits
        // that the player has not yet confirmed on the options page.
        options.pending = Options;
        Restore_Game_Settings(TempOptions);
    }
    if (campaign_page || page == Page::examples) {
        auto& record = campaign_page ? options.record_campaign : options.record_example;
        record = SendDlgItemMessageA(dialog.handle, record_game, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }
    if (page == Page::trials || page == Page::maps) {
        options.bases.record = SendDlgItemMessageA(dialog.handle, record_game, BM_GETCHECK, 0, 0) == BST_CHECKED;
        options.bases.play_blue = SendDlgItemMessageA(dialog.handle, choose_blue, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }
    if (page == Page::trials) {
        auto selected = [&](int id) {
            return SendDlgItemMessageA(dialog.handle, id, BM_GETCHECK, 0, 0) == BST_CHECKED;
        };
        options.engineers = selected(train_engineers);
        options.shields = selected(plant_shields);
        options.defenses = selected(build_sentry);
        options.engine_sidebar = selected(original_sidebar);
        options.resume_factory = selected(resume_factory);
        if (options.resume_factory && options.bases.record) return -1;
    }
    if ((button == 1670 || button == IDCANCEL) && page == Page::options &&
        (Options.GameSpeed != 1 || Options.ScrollMethod != 2 || Options.AutoScroll)) return -1;
    bool keys_changed = dialog.shortcuts && dialog.shortcuts->applied;
    auto previous = keys_changed ? std::move(options.bindings) : ra2::game::Bindings{};
    if (keys_changed) options.bindings = dialog.shortcuts->capture();
    if (!button && (keys_changed || dialog.applied) && !ra2::game::save_settings(options.bindings, previous)) {
        std::fprintf(stderr, "ra2: settings apply only to this session, profile is read-only or unavailable\n");
    }
    return rc;
}

struct MenuData {
    ra2::game::Packages packages;
    std::unique_ptr<ra2::game::MenuText> text;
    std::unique_ptr<Library> audio;
    explicit MenuData(bool self_test)
    {
        packages.mount_core();
        text = std::make_unique<ra2::game::MenuText>();
        audio = std::make_unique<Library>(packages, !self_test);
    }
};

int exercise(Preferences options)
{
    std::unique_ptr<MenuData> data;
    struct Step { Page page; int button, result; };
    const Step steps[] = {
        {Page::main,1668,2}, {Page::installation,1861,accept},
        {Page::installation,rescan,rescan}, {Page::installation,reset_folder,reset_folder},
        {Page::installation,choose_art,choose_art}, {Page::installation,reset_art,reset_art},
        {Page::installation,unit_art_button,unit_art_button},
        {Page::installation,1670,back}, {Page::main,1372,5}, {Page::options,1486,1486},
        {Page::keys,1670,back}, {Page::options,1670,back}, {Page::options,IDCANCEL,back},
        {Page::main,1667,1}, {Page::single,1672,8}, {Page::single,1674,10}, {Page::single,1675,opponent},
        {Page::single,installed_button,installed_button}, {Page::installed,1861,accept},
        {Page::installed,installed_resume,installed_resume}, {Page::installed,1670,back},
        {Page::single,1690,campaign}, {Page::single,1691,campaign_resume},
        {Page::single,example_button,select_example}, {Page::examples,1861,accept},
        {Page::examples,load_campaign,resume_custom}, {Page::examples,1670,back},
        {Page::single,1694,select_campaign}, {Page::campaigns,1861,accept},
        {Page::campaigns,browse_button,browse}, {Page::campaigns,load_campaign,resume_custom}, {Page::campaigns,1670,back},
        {Page::single,1676,scout}, {Page::trials,1672,8}, {Page::trials,1673,9},
        {Page::trials,1401,11}, {Page::trials,1674,10}, {Page::trials,1675,opponent},
        {Page::trials,1676,scout}, {Page::trials,1677,base_host}, {Page::trials,1678,base_join},
        {Page::trials,1692,flight}, {Page::trials,1693,naval},
        {Page::trials,skirmish_button,engine_skirmish}, {Page::trials,1670,back},
        {Page::single,1401,11},
        {Page::maps,browse_button,browse}, {Page::maps,1733,accept}, {Page::maps,ra2::game::MapGenerator::button,generate_map},
        {Page::maps,1411,fight}, {Page::maps,1412,map_production},
        {Page::maps,1413,map_skirmish}, {Page::maps,1414,map_duel}, {Page::maps,1415,map_computer},
        {Page::maps,1416,map_host}, {Page::maps,1417,map_join}, {Page::maps,1418,map_bases},
        {Page::maps,1419,base_host}, {Page::maps,1420,base_join}, {Page::maps,1421,custom_mission},
        {Page::maps,skirmish_button,engine_skirmish}, {Page::maps,1472,back},
        {Page::single,1673,9}, {Page::saves,pick_save_button,pick_save}, {Page::saves,1670,back}, {Page::single,1670,back},
        {Page::main,1670,4}, {Page::movies,1679,15}, {Page::movies,1678,14},
        {Page::files,browse_button,browse}, {Page::files,1861,accept}, {Page::files,1670,back},
        {Page::movies,model_button,model_button}, {Page::models,browse_button,browse},
        {Page::models,1861,accept}, {Page::models,IDCANCEL,back}, {Page::models,1670,back},
        {Page::movies,image_button,image_button}, {Page::images,browse_button,browse},
        {Page::images,1861,accept}, {Page::images,IDCANCEL,back}, {Page::images,1670,back},
        {Page::movies,1677,13}, {Page::sounds,OptionsDialog::save,back}, {Page::sounds,IDCANCEL,back}, {Page::movies,1670,back},
        {Page::main,1400,3}, {Page::network,NetworkDialog::address_button,NetworkDialog::addresses},
        {Page::network,IDOK,NetworkDialog::start},
        {Page::network,IDCANCEL,back}, {Page::network,NetworkDialog::browse_button,NetworkDialog::browse},
        {Page::network,NetworkDialog::saves_button,NetworkDialog::saves},
        {Page::network_saves,browse_button,browse}, {Page::network_saves,1039,accept}, {Page::network_saves,1670,back},
        {Page::network,NetworkDialog::saves_button,NetworkDialog::saves},
        {Page::network_saves,1039,accept}, {Page::network_saves,1670,back},
        {Page::main,1006,leave}
    };
    bool checked = Options.ToolTips;
    const auto udp_slot = "p5-c2-s3-airbase-" + std::string(64,'a');
    const auto serial_slot = "serial-p2-c0-s2-solo-" + std::string(64,'b');
    const char* test_campaign = std::getenv("RA2_TEST_INSTALLED_CAMPAIGN");
    for (auto step : steps) {
        if (step.page == Page::installed && step.result != back && !test_campaign) continue;
        std::string file;
        if (!data) data = std::make_unique<MenuData>(true);
        const bool returning = step.result == back && (step.page == Page::network_saves ||
                                                        step.page == Page::trials || step.page == Page::maps ||
                                                        step.page == Page::single || step.page == Page::movies);
        const char* status = returning ?
            ra2::i18n::translate(ra2::game::lan_message(ra2::game::LanNotice::missing)) : "";
        if (step.button == reset_art) status = ra2::i18n::translate(invalid_art);
        if (step.button == NetworkDialog::browse_button)
            options.network.field = "/test/other.zip:river.yro:Lake.map";
        if (step.page == Page::network_saves) {
            // Feed the same parser as the Python helper without touching
            // a user's slots, opening a connection or needing an opponent.
            std::istringstream rows(
                "2026-01-01 09:00\tbase\t1\t2\t0\t40\tudp\t/river\thost\n"
                "2026-01-01 08:30\tsolo\t1\t2\t0\t30\tudp\t/river\tbad-river\n"
                "2026-01-01 08:00\tairbase\t3\t3\t2\t1234567899\tudp\tRiver.zip:Lake.map\t" + udp_slot + "\n"
                "2026-01-01 07:59\tairbase\t3\t3\t2\t1234567890\tudp\tRiver.zip:Lake.map\tprevious-" + udp_slot + "\n"
                "2026-01-01 07:00\tsolo\t2\t2\t0\t1234567899\tserial\t-\t" + serial_slot + "\n"
                "2026-01-01 06:59\tsolo\t2\t2\t0\t1234567890\tserial\t-\tprevious-" + serial_slot + "\n"
                "2026-01-01 06:00\tbase\t1\t3\t0\t123\tserial\t-\tbad-count\n"
                "2026-01-01 05:00\tbase\t2\t2\t0\t123\tudp\t-\tbad-id\textra\n");
            options.picker.rows = ra2::game::network_saves(rows, ra2::game::serial_port(options.network.save_port));
        }
        int result = navigate(data->packages, options, step.page, file, status, step.button);
        if (result != step.result || g_DialogCount) {
            std::fprintf(stderr, "ra2: dialog %d, button %d: got %d, expected %d, %d dialogs left\n",
                         int(step.page), step.button, result, step.result, g_DialogCount);
            return 1;
        }
        if (step.page == Page::installed && result != back && (!test_campaign || file != test_campaign)) return 1;
        if (step.page == Page::examples && result != back && file != "training") return 1;
        // Simulate the absolute path returned by the picker. Don't open the
        // file here; the picker exercises real files in its own scratch dir.
        if (media_files(step.page)) {
            const char* path = step.page == Page::images ? "/test/图片 1/帧 2.ShP" :
                               step.page == Page::models ? "/test/模型 1/机翼.VxL" : "/test/影片 1/片头.VqA";
            if (result == browse) media_path(options, step.page) = path;
            if (result == accept && file != path) return 1;
        }
        if (step.page == Page::network && result == NetworkDialog::saves) options.picker = {};
        if (step.page == Page::network_saves && result == browse)
            options.picker.field = "/new/River.zip:Lake.map";
        if (step.page == Page::network_saves && result == accept) {
            const auto port = options.network.save_port;
            const std::vector<std::string> udp{"--load-network-save", "previous-" + udp_slot, "--port", "35123",
                                               "--battlefield", "/new/River.zip:Lake.map", "--player-name=溪谷"};
            const std::vector<std::string> cable{"--load-network-save", "previous-" + serial_slot, "--serial", "COM3"};
            const auto& expected = ra2::game::serial_port(port) ? cable : udp;
            if (file != expected[1] || options.picker.arguments(options.network) != expected) return 1;
        }
        if (result == 10 && step.page == Page::single) {
            data.reset();
            if (production_view(true)) return 1;
        }
        if ((result == 8 && step.page == Page::single) || (result == accept && step.page == Page::maps)) {
            data.reset();
            if (result == 8) {
                if (battle_view(true, ra2::game::stop_key(options.bindings))) return 1;
            } else if (!file.empty() || terrain_view(true, false)) return 1;
        }
    }
    if (options.bindings['J'] != "StopObject" || checked == Options.ToolTips) return 1;
    if (!ra2::game::exercise_lan_options() || g_DialogCount) {
        std::fputs("ra2: LAN addresses dialog failed\n", stderr);
        return 1;
    }
    if (!ra2::game::exercise_base_dialog() || g_DialogCount) {
        std::fputs("ra2: base setup dialog failed\n", stderr);
        return 1;
    }
    if (!ra2::game::exercise_file_picker() || g_DialogCount) {
        std::fputs("ra2: local file browser failed\n", stderr);
        return 1;
    }
    if (!ra2::game::exercise_save_dialog() || g_DialogCount) {
        std::fputs("ra2: save details dialog failed\n", stderr);
        return 1;
    }
    if (!ra2::game::exercise_unit_art_dialog() || g_DialogCount) {
        std::fputs("ra2: unit art dialog failed\n", stderr);
        return 1;
    }
    if (!ra2::game::exercise_replay_dialog() || g_DialogCount) {
        std::fputs("ra2: replay dialog failed\n", stderr);
        return 1;
    }
    std::puts("ra2: menu, single player, map list, saves, movies, options, exit; mouse and ToolTips OK");
    return 0;
}
} // namespace

int menu_view(bool self_test)
{
    if (Options.ScreenWidth < 0) Options.ScreenWidth = 800;
    if (Options.ScreenHeight < 0) Options.ScreenHeight = 600;
    OwnerDraw::Register_Control_Classes();
    auto data = std::make_unique<MenuData>(self_test);
    Preferences options{ra2::game::load_settings(true, !self_test)};
    check_resolution();
#ifdef RA2_TEST_LAN_MENU
    if (self_test && network_test.begin()) self_test = false;
#endif
    if (self_test) {
        data.reset();
        return exercise(std::move(options));
    }
    Page page = Page::main, network_parent = page;
    std::string status;
    auto configure = [&](const std::string& path, auto setup) {
        if (path.find('/') == std::string::npos) return setup();
        // CCFileClass searches the global MIX list first. Close it before
        // looking for map-local terrain, but keep the loaded labels and font.
        auto labels = std::move(data->text);
        data.reset();
        return setup();
    };
    auto play = [&](const std::vector<std::string>& params) {
        std::vector<const char*> args;
        for (const auto& param : params) args.push_back(param.c_str());
        // Replays contain pixel coordinates in the original recording resolution.
        const auto size = std::to_string(Options.ScreenWidth) + "x" + std::to_string(Options.ScreenHeight);
        if (std::find(params.begin(), params.end(), "--replay-file") == params.end()) {
            args.emplace_back("--resolution");
            args.push_back(size.c_str());
        }
#ifdef RA2_TEST_LAN_MENU
        if (network_test.port) args.emplace_back("--self-test");
#endif
        data.reset();
        const int rc = ra2::game::launch_trial(int(args.size()), args.data(), true);
        if (auto* reason = ra2::game::lan_message(ra2::game::LanNotice(rc)))
            status = ra2::i18n::translate(reason);
        else if (rc && page == Page::movies) status = "Could not play this replay";
        else if (rc && (page == Page::saves || page == Page::network_saves))
            status = "Check the save and its original map files";
        else if (rc == 2 && std::find(params.begin(), params.end(), "--resume") != params.end())
            status = "No compatible F6 save for these settings";
        else if (rc == 2 && page == Page::examples) status = "Check the examples directory";
        else if (rc == 2 && page == Page::campaigns) status = "Check the campaign file and mission names";
        else if (rc == 2 && std::find(params.begin(), params.end(), "--scenario") != params.end())
            status = "Choose the built-in field or an exported trial map";
        else if (rc) status = "Could not start the trial. See console for details.";
        // A paused trial can save changes in another process.
        data = std::make_unique<MenuData>(false);
        ra2::game::refresh_settings(options.bindings);
        check_resolution();
    };
    while (MainWindow) {
        if (!data) data = std::make_unique<MenuData>(false);
        if (page == Page::network_saves)
            options.picker.rows = ra2::game::network_saves(ra2::game::serial_port(options.network.save_port));
        std::string file;
        const int choice = navigate(data->packages, options, page, file, status, 0);
#ifdef RA2_TEST_LAN_MENU
        // Destroy the old dialog before queuing keys for the next one.
        if (network_test.port && !network_test.next(choice)) return 1;
#endif
        status.clear();
        if (choice == leave) return 0;
        if (page == Page::main && choice == 2) {
            page = Page::installation;
            continue;
        }
        if (page == Page::installation && choice == unit_art_button) {
            // Inspect local images with the same archive order as a trial.
            data.reset();
            using ra2::game::SetupResult;
            const auto result = ra2::game::unit_art_dialog();
            if (result == SetupResult::leave) return 0;
            if (result == SetupResult::start) status = "Art profile saved for this folder.";
            if (result == SetupResult::error) status = "Could not save art settings. No changes made.";
            continue;
        }
        if (page == Page::installation && (choice == accept || choice == reset_folder || choice == rescan ||
                                           choice == choose_art || choice == reset_art)) {
            using ra2::game::FolderResult;
            using ra2::game::SetupResult;
            std::string target;
            if (choice == accept || choice == choose_art) {
                const auto kind = choice == accept ? FileKind::folder : FileKind::art_profile;
                auto result = ra2::game::pick_file(kind, target);
                if (result == SetupResult::leave) return 0;
                if (result == SetupResult::error) status = "Could not open file browser";
                if (result != SetupResult::start) continue;
            }
            if (choice == choose_art || choice == reset_art) {
                using ra2::game::ArtProfileResult;
                switch (ra2::game::set_art_profile(target)) {
                case ArtProfileResult::saved:
                    status = choice == choose_art ? "Art profile saved for this folder." :
                                                   "Restored default art for this folder.";
                    break;
                case ArtProfileResult::invalid:
                    status = invalid_art;
                    break;
                case ArtProfileResult::unavailable:
                    status = "Could not save art settings. No changes made.";
                    break;
                }
                continue;
            }
            // Close all old MIX handles, sound streams and CSF translations
            // before switching the engine's current directory.
            data.reset();
            if (choice != rescan) {
                const auto result = ra2::game::change_menu_directory(target);
                if (result == FolderResult::unavailable) {
                    status = "Cannot open this folder";
                    continue;
                }
                status = result == FolderResult::temporary ? "Folder changed for this session only" :
                         target.empty() ? "Folder reset" : "Folder saved for the menu";
            }
            data = std::make_unique<MenuData>(false);
            options.bindings = ra2::game::load_settings(true);
            check_resolution();
            options.map.clear();
            options.campaign_file.clear();
            options.installed_id.clear();
            options.network.field.clear();
            options.picker = {};
            options.external_save.clear();
            options.movie.clear();
            options.model.clear();
            options.image.clear();
            continue;
        }
        if (page == Page::network_saves && choice == accept) {
            play(options.picker.arguments(options.network));
            continue;
        }
        if (page == Page::saves && (choice == pick_save || choice == accept)) {
            using ra2::game::SetupResult;
            if (choice == pick_save) {
                auto result = ra2::game::pick_file(FileKind::save, options.external_save);
                if (result == SetupResult::leave) return 0;
                if (result == SetupResult::error) status = "Could not open file browser";
                if (result != SetupResult::start) continue;
                file = options.external_save;
            }
            auto result = ra2::game::save_dialog(file);
            if (result == SetupResult::leave) return 0;
            if (result == SetupResult::error) status = "Could not read save";
            continue;
        }
        if (choice == browse || (page == Page::network && choice == NetworkDialog::browse)) {
            using ra2::game::SetupResult;
            const auto kind = page == Page::saves ? options.external : page == Page::files ? FileKind::movie :
                              page == Page::models ? FileKind::model : page == Page::images ? FileKind::image :
                              page == Page::maps || page == Page::network || page == Page::network_saves ?
                              FileKind::field : FileKind::campaign;
            if (kind == FileKind::none) continue;
            std::string selected = page == Page::network ? options.network.field :
                                   page == Page::network_saves ? options.picker.field :
                                   page == Page::saves ? "" : file;
            auto result = ra2::game::pick_file(kind, selected);
            if (result == SetupResult::leave) return 0;
            if (result == SetupResult::error) status = "Could not open file browser";
            if (result == SetupResult::start) {
                if (page == Page::saves)
                    play({"--load-save", file, ra2::game::source_option(kind), selected});
                else if (page == Page::maps) options.map = selected;
                else if (media_files(page)) media_path(options, page) = selected;
                else if (page == Page::network) options.network.field = selected;
                else if (page == Page::network_saves) options.picker.field = selected;
                else options.campaign_file = selected;
            }
            continue;
        }
        if (page == Page::maps) options.map = file;
        if (page == Page::maps && choice == generate_map) {
            std::vector<std::string> params;
            std::string generated;
            if (auto* note = options.generator.request(generated, params)) {
                status = note;
                continue;
            }
            if (!params.empty()) play(params);
            if (!status.empty()) {
                status = "Could not generate the map";
            } else {
                options.select_generated_map(generated);
                status = params.empty() ? "Selected the existing map" : "Generated map selected";
            }
            continue;
        }
        if (choice == back) {
            page = page == Page::maps || page == Page::saves || page == Page::trials ||
                   page == Page::campaigns || page == Page::installed || page == Page::examples ? Page::single :
                   media_files(page) || page == Page::sounds ? Page::movies :
                    page == Page::keys ? Page::options :
                   page == Page::network_saves ? Page::network :
                   page == Page::network ? network_parent : Page::main;
        } else if (page == Page::trials || (page == Page::maps &&
                   std::any_of(std::begin(map_actions), std::end(map_actions),
                               [=](const MenuAction& item) { return item.choice == choice && item.argument; }))) {
            auto* first = page == Page::trials ? std::begin(trial_actions) : std::begin(map_actions);
            auto* end = page == Page::trials ? std::end(trial_actions) : std::end(map_actions);
            auto* action = std::find_if(first, end, [&](const auto& item) { return item.choice == choice; });
            if (action == end) return 1;
            std::vector<std::string> params;
            const bool bases = action->argument && !std::strcmp(action->argument,"--base-battle");
            if (bases) {
                using ra2::game::SetupResult;
                auto& settings = action->role ? options.quick_lan : options.bases;
                auto result = configure(file, [&] {
                    return ra2::game::base_dialog(settings,file,action->role);
                });
                if (result == SetupResult::leave) return 0;
                if (result == SetupResult::error)
                    status = "Could not start battle. Check player start points.";
                if (result != SetupResult::start) continue;
                params = settings.arguments(file,action->role);
            } else {
                if (action->argument) params.push_back(action->argument);
                if (action->choice == opponent || action->choice == engine_skirmish) {
                    if (options.engineers) params.emplace_back("--engineers");
                    if (options.shields) params.emplace_back("--shields");
                    if (options.defenses) params.emplace_back("--defenses");
                }
                if (action->choice == opponent || action->choice == flight || action->choice == naval ||
                    action->choice == engine_skirmish) {
                    if (options.engine_sidebar) params.emplace_back("--engine-sidebar");
                    if (options.resume_factory && action->choice != engine_skirmish) params.emplace_back("--resume");
                }
                if (options.bases.play_blue && action->argument && !std::strcmp(action->argument, "--skirmish"))
                    params.insert(params.end(), {"--side", "blue"});
                if (action->choice == custom_mission) {
                    if (!file.empty()) params.push_back(ra2::game::file_argument(file));
                } else if (!file.empty()) params.insert(params.end(), {"--battlefield", ra2::game::file_argument(file)});
            }
            const bool record = action->role ? options.quick_lan.record : options.bases.record;
            if (record && !(bases && (action->role ? options.quick_lan.resume : options.bases.resume)) &&
                !ra2::game::add_recording(params, true)) {
                status = "Recording unavailable";
                continue;
            }
            play(params);
        } else if (page == Page::single && choice == select_example) {
            page = Page::examples;
        } else if (page == Page::examples && (choice == accept || choice == resume_custom)) {
            options.example = file;
            auto params = file == "river" ? std::vector<std::string>{"--river"}
                                          : std::vector<std::string>{"--example", file};
            if (choice == resume_custom) params.emplace_back("--resume");
            else if (!ra2::game::add_recording(params, options.record_example)) {
                status = "Recording unavailable";
                continue;
            }
            play(params);
        } else if (page == Page::single && choice == installed_button) {
            page = Page::installed;
        } else if (page == Page::installed && (choice == accept || choice == installed_resume)) {
            if (file.empty()) continue;
            data.reset();
            const int rc = ra2::game::launch_installed_campaign(ra2::files::game_root(), file, choice == installed_resume);
            if (rc == 13) status = "No compatible F6 save for these settings";
            else if (rc) status = "Could not start the campaign. Check Game files.";
            data = std::make_unique<MenuData>(false);
            ra2::game::refresh_settings(options.bindings);
            check_resolution();
        } else if (page == Page::single && choice == select_campaign) {
            page = Page::campaigns;
        } else if ((page == Page::campaigns && (choice == accept || choice == resume_custom)) ||
                   (page == Page::single && (choice == campaign || choice == campaign_resume))) {
            std::vector<std::string> params;
            if (page == Page::campaigns) {
                options.campaign_file = file;
                if (file.empty()) params.emplace_back("--sample-campaign");
                else params.insert(params.end(),{"--campaign",ra2::game::file_argument(file)});
            } else params.emplace_back("--campaign");
            if (choice == resume_custom || choice == campaign_resume) params.emplace_back("--resume");
            else if (!ra2::game::add_recording(params, options.record_campaign)) {
                status = "Recording unavailable";
                continue;
            }
            play(params);
        } else if (page == Page::movies && choice == 15) {
            using ra2::game::SetupResult;
            std::vector<std::string> params;
            auto result = ra2::game::replay_dialog(params, ra2::game::maps(data->packages), options.map);
            if (result == SetupResult::leave) return 0;
            if (result == SetupResult::error) status = "Could not play this replay";
            if (result == SetupResult::start) play(params);
        } else if (choice == scout) page = Page::trials;
        else if (choice == 1) page = Page::single;
        else if (choice == 3 || choice == 1485 || choice == map_duel) {
            network_parent = page;
            if (choice == map_duel) {
                options.network.mode = NetworkDialog::Mode::duel;
                options.network.field = options.map;
            }
            page = Page::network;
        } else if (page == Page::network && choice == NetworkDialog::saves) {
            options.picker = {};
            page = Page::network_saves;
        } else if (page == Page::network && choice == NetworkDialog::addresses) {
            using ra2::game::LanOptionsResult;
            auto result = ra2::game::lan_options();
            if (result == LanOptionsResult::leave) return 0;
            if (result == LanOptionsResult::error) status = "Could not update LAN addresses";
        } else if (page == Page::network && choice == NetworkDialog::start) {
            auto& network = options.network;
            if (network.mode == NetworkDialog::Mode::duel) {
                data.reset();
                if (battle_view(false, ra2::game::stop_key(options.bindings), &network.match,
                                network.field.empty() ? nullptr : network.field.c_str()))
                    status = "Cannot start LAN game. Check port and IP settings.";
            } else {
                using ra2::game::SetupResult;
                std::vector<std::string> params;
                auto result = configure(network.field, [&] { return network.prepare(params); });
                if (result == SetupResult::leave) return 0;
                if (result == SetupResult::error) status = "Could not start battle. Check player start points.";
                if (result == SetupResult::start) play(params);
            }
        } else if (choice == 4) page = Page::movies;
        else if (choice == 5) page = Page::options;
        else if (choice == 1486) page = Page::keys;
        else if (choice == 9) page = Page::saves;
        else if (choice == 11) page = Page::maps;
        else if (page == Page::movies && choice == 13) page = Page::sounds;
        else if (page == Page::movies && choice == 14) page = Page::files;
        else if (page == Page::movies && choice == model_button) page = Page::models;
        else if (page == Page::movies && choice == image_button) page = Page::images;
        else if (choice == 8) {
            data.reset();
            if (battle_view(false, ra2::game::stop_key(options.bindings))) status = "Could not open the combat test";
        } else if (choice == 10 || choice == opponent || choice == map_production || choice == map_skirmish) {
            data.reset();
            if (production_view(false, choice == opponent || choice == map_skirmish, true,
                                file.empty() ? nullptr : file.c_str()))
                status = file.empty() ? "Could not start base simulation" :
                                        "Could not start battle. Check player start points.";
        } else if (choice == fight) {
            data.reset();
            if (battle_view(false, ra2::game::stop_key(options.bindings), nullptr,
                            file.empty() ? nullptr : file.c_str()))
                status = "Could not start battle. Check player start points.";
        } else if (choice == resume_save) {
            play({"--load-save", file});
        } else if (choice == accept) {
            data.reset();
            if (page == Page::files) {
                options.movie = file;
                if (play_movie(file.c_str(), false)) status = "Could not play movie";
            } else if (page == Page::models) {
                options.model = file;
                if (ra2::game::voxel_view(file.c_str(), false)) status = "Could not open model";
            } else if (page == Page::images) {
                options.image = file;
                if (ra2::game::image_view(file.c_str(), false)) status = "Could not open image";
            } else if (file.empty()) {
                if (terrain_view(false)) status = "Could not open the infantry test";
            } else if (ra2::game::landscape_view(file.c_str(), false)) status = "Could not load terrain";
        } else return 1;
    }
    return 0;
}
