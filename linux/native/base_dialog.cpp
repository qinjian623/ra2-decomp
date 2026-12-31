// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <array>
#include "connection_port.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include "always.h"
#include "base_dialog.h"
#include "team_labels.h"
#include "file_picker.h"
#include "replay_dialog.h"
#include "input_events.h"
#include "battle_fields.h"
#include "land.hh"
#include "msgloop.h"
#include "screen.h"
#include "windlg.h"
#include "../audio/library.h"
#include <commctrl.h>

namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void End_Dialog(HWND);
int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Display_Dialog(HWND);
}

namespace ra2::game {
namespace {
using namespace pixels;

constexpr int credits[] = {5000, 10000, 15000, 20000, 30000, 50000};
constexpr const char* levels[] = {"easy", "normal", "hard"};
constexpr const char* ai_choices[] = {"Default", "Easy", "Normal", "Hard"};
constexpr int ai_player = 17262, ai_level = 17263, sites_box = 17264;
constexpr int play_blue = 17188, air_support = 17189, shield = 17190, sidebar = 17194;
constexpr int record = 1686, start = 1559, resume = 1450, back = 1472, message = 1685;
constexpr int red = 1698, blue = 1315, money = 1294, view = 1296, skill = 1291, port = 1696;
constexpr int opponents = 17197, engineers = 17198, navy = 17205, repack = 17214, eliminate = 17215, crates = 17216;
constexpr int sentry = 17217, units = 17219, ally_build = 17229, strait_box = 17230;
constexpr int max_units = 10, unit_row = 16;
constexpr const char* offline_name[] = {"PLAYER", "AI 1", "AI 2", "AI 3", "AI 4", "AI 5", "AI 6", "AI 7"};
constexpr int start_controls[] = {red, blue, 17195, 17196, 17206, 17207, 17208, 17209};
constexpr int team_controls[] = {17201, 17202, 17203, 17204, 17210, 17211, 17212, 17213};
constexpr Color red_ink = rgb(0xff9480), blue_ink = rgb(0x7bbcff);
constexpr Color seat_ink[] = {red_ink, blue_ink, rgb(0x6fd68b), rgb(0xf2d476),
                              rgb(0xffae61), rgb(0xff9dc9), rgb(0x55def2), rgb(0xc995fc)};
constexpr const char* seat_name[] = {"1 RED", "2 BLUE", "3 GREEN", "4 YELLOW",
                                    "5 ORANGE", "6 PINK", "7 CYAN", "8 PURPLE"};

// Show the same terrain categories as the game, including blocked ground.
void preview(Canvas c, const Landscape& map, const std::vector<GroundTile>& ground, const std::array<int,8>& starts, int players)
{
    const int x = 34, y = 160, w = 278, h = players > 4 ? 230 : 242;
    c.box(x, y, w, h, border);
    c.box(x+1, y+1, w-2, h-2, rgb(0x08151e));
    int xmin = 10000, xmax = -10000, ymin = xmin, ymax = xmax;
    auto bounds = [&](MapPoint pos, int z) {
        const int u = 2 * (pos.x - pos.y), v = pos.x + pos.y - z;
        xmin = std::min(xmin, u); xmax = std::max(xmax, u);
        ymin = std::min(ymin, v); ymax = std::max(ymax, v);
    };
    std::array<int,8> heights{};
    for (const auto& tile : map.tiles) {
        if (tile.local) bounds(tile.pos, tile.height);
        for (size_t i = 0; i < map.starts.size() && i < heights.size(); ++i)
            if (tile.pos.x == map.starts[i].x && tile.pos.y == map.starts[i].y) heights[i] = tile.height;
    }
    for (size_t i = 0; i < map.starts.size(); ++i) bounds(map.starts[i], heights.at(i));
    const double scale = std::min(double(w-30)/(xmax-xmin+4), double(h-30)/(ymax-ymin+2));
    auto point = [&](MapPoint p, int z) -> SDL_Point {
        return {x+w/2 + int(std::lround((2*(p.x-p.y) - (xmin+xmax)*.5) * scale)),
                y+h/2 + int(std::lround((p.x+p.y-z - (ymin+ymax)*.5) * scale))};
    };
    for (std::size_t i = 0; i < map.tiles.size(); ++i) {
        const auto& tile = map.tiles[i];
        if (!tile.local) continue;
        auto p = point(tile.pos, tile.height);
        int t = 115 * (tile.height - map.low) / std::max(1, map.high - map.low);
        Color shade = rgb(0x255750 + t*0x010100 + (t/2));
        switch (ground[i].land) {
        case LAND_ICE: shade = rgb(0x9dc6d2); break;
        case LAND_WATER: shade = rgb(0x34648c); break;
        case LAND_ROCK: case LAND_TUNNEL: shade = rgb(0x60574e); break;
        case LAND_BEACH: shade = rgb(0xb2a378); break;
        case LAND_ROAD: shade = rgb(0x837560); break;
        case LAND_RAILROAD: shade = rgb(0x535452); break;
        case LAND_ROUGH: shade = rgb(0x667351); break;
        default:
            if (map.theater.empty() && tile.tile) shade = rgb(0xb39a68);
        }
        if (ground[i].bridge) shade = ground[i].broken() ? rgb(0x26658c) : rgb(0xc9ac86);
        if (ground[i].ore) shade = ground[i].ore > 15 ? rgb(0x46e9cc) : rgb(0xf5cc68);
        c.diamond(p.x, p.y, std::max(1, int(std::ceil(scale))), shade);
    }
    const int markers = int(map.starts.size());
    for (int i = 0; i < markers; ++i) {
        auto p = point(map.starts[i], heights[i]);
        Color ink = muted;
        for (int seat = 0; seat < players; ++seat)
            if (i + 1 == starts[seat]) ink = seat_ink[seat];
        c.box(p.x-10,p.y-10,21,21,dark);
        c.box(p.x-9,p.y-9,19,19,ink);
        c.label(p.x-5,p.y-7,std::to_string(i+1).c_str(),dark,2);
    }
}

// Show the local area and mirrored banks from bridge_sample._field without
// opening a user map or assuming that a portable example has been unpacked.
void preview_river(Canvas c, const std::array<int,8>& starts)
{
    Landscape map;
    map.starts.assign(std::begin(fields::river::starts),std::end(fields::river::starts));
    map.tiles.reserve(std::size(fields::river::ground));
    std::vector<GroundTile> ground;
    ground.reserve(std::size(fields::river::ground));
    constexpr int land[] = {LAND_CLEAR,LAND_WATER,LAND_ROAD,LAND_ROCK};
    for (auto cell : fields::river::ground) {
        map.tiles.push_back({{cell.x,cell.y},0,0,0,true});
        ground.push_back({land[cell.surface],0,cell.bridge,0,cell.ore});
    }
    preview(c,map,ground,starts,2);
}

void preview_builtin(Canvas c, const std::array<int,8>& choices, int players, bool lake, bool divided)
{
    // Generate both the map and this preview from battle_fields.py.
    auto show = [&](int width, int height, const auto& points, const auto& ore,
                    MapPoint lake_ore, const auto& water, const auto& road) {
        Landscape map;
        map.starts.assign(points,points+players);
        const int size = width + height;
        std::vector<GroundTile> cells(size * size), ground;
        auto at = [&](MapPoint p) -> GroundTile& { return cells.at(p.x + p.y * size); };
        if (lake) {
            for (auto p : water) at(p).land = LAND_WATER;
        } else {
            for (auto p : road) at(p).land = LAND_ROAD;
        }
        for (int i = 0; i <= players; ++i) {
            const auto p = !i && lake ? lake_ore : ore[i];
            for (int x = 0; x < 3; ++x) for (int y = 0; y < 2; ++y)
                at({p.x+x,p.y+y}).ore = 8;
        }
        for (int x = 1; x < size; ++x) for (int y = 1; y < size; ++y) {
            if (x+y < width+5 || x+y > width+2*(height-4) || std::abs(x-y) >= width-4) continue;
            map.tiles.push_back({{x,y}, 0, 0, 0, true});
            ground.push_back(at({x,y}));
        }
        preview(c,map,ground,choices,players);
    };
    if (players <= int(std::size(fields::compact::starts))) {
        using namespace fields::compact;
        if (divided) show(width,height,starts,ore,lake_ore[0],strait,road);
        else show(width,height,starts,ore,lake_ore[0],water,road);
    } else {
        using namespace fields::large;
        show(width,height,starts,ore,lake_ore[0],water,road);
    }
}

struct Dialog {
    BaseOptions settings;
    const char* role;
    const std::string& path;
    Landscape map;
    const std::vector<GroundTile> ground = load_ground(map,path);
    Screen screen{800,600};
    HWND handle = nullptr;
    SetupResult result = SetupResult::pending;
    bool repaint = false;
    int selected_ai = 0;

    ~Dialog() { if (handle) OwnerDraw::End_Dialog(handle); }

    int choice(int id) const { return int(SendDlgItemMessageA(handle, id, CB_GETCURSEL, 0, 0)); }

    int player_count() const { return settings.players; }
    int ai_count() const { return settings.ai_count(role); }
    int start_count() const
    {
        if (settings.river) return int(std::size(fields::river::starts));
        return path.empty() ? int(std::size(start_controls)) : int(map.starts.size());
    }
    int limit() const { return role ? player_count() : std::min(int(std::size(start_controls)), start_count()); }

    bool strait_selected() const
    {
        return settings.can_use_strait(path) &&
               SendDlgItemMessageA(handle,strait_box,BM_GETCHECK,0,0) == BST_CHECKED;
    }

    void update_strait()
    {
        if (!path.empty() || settings.river) return;
        const bool available = settings.can_use_strait(path);
        auto box = GetDlgItem(handle,strait_box);
        EnableWindow(box,available);
        ShowWindow(box,available ? SW_SHOW : SW_HIDE);
        const bool forced = strait_selected();
        SetDlgItemTextA(handle,1448,forced ? "Built-in strait" : "[Test] Built-in field");
        SendDlgItemMessageA(handle,navy,BM_SETCHECK,forced || settings.naval_support ? BST_CHECKED : BST_UNCHECKED,0);
        EnableWindow(GetDlgItem(handle,navy),!forced);
    }

    // The selector lists only the computers in this match. Keep choices for
    // temporarily hidden opponents, including when cancelling a resize.
    void layout_ai()
    {
        const int count = ai_count();
        if (!count) return;
        HWND box = GetDlgItem(handle, ai_player);
        if (SendMessageA(box, CB_GETCOUNT, 0, 0) == count) return;
        SendMessageA(box, CB_RESETCONTENT, 0, 0);
        for (int i = 0; i < count; ++i)
            SendMessageA(box, CB_ADDSTRING, 0, LPARAM(offline_name[i+1]));
        SendMessageA(box, CB_SETITEMHEIGHT, WPARAM(-1), 23);
        SendMessageA(box, CB_SETITEMHEIGHT, 0, 20);
        MoveWindow(box, 344, 50, 118, 27 + 20*count, FALSE);
        int active = std::min(selected_ai, count-1);
        SendMessageA(box, CB_SETCURSEL, active, 0);
        SendDlgItemMessageA(handle, ai_level, CB_SETCURSEL, settings.ai_levels[active], 0);
        EnableWindow(box, count > 1);
        ShowWindow(box, SW_SHOW);
    }

    void layout_starts(int previous)
    {
        update_strait();
        layout_ai();
        const int players = player_count();
        const int step = players == 2 ? 147 : 284 / players;
        const int height = 27 + 20 * std::min(5, start_count());
        constexpr int team_height = 27 + 20 * int(team_labels.size());
        auto selected = positions();
        for (int i = 0; i < limit(); ++i) {
            HWND box = GetDlgItem(handle,start_controls[i]);
            if (i < players) {
                // On adding a computer keep the other players' choices intact.
                if (i >= previous && !role) {
                    auto taken = [&](int n) {
                        return std::find(selected.begin(), selected.begin()+i, n) != selected.begin()+i;
                    };
                    if (selected[i] < 1 || taken(selected[i])) {
                        int n = 1;
                        while (taken(n)) ++n;
                        selected[i] = n;
                        SendMessageA(box,CB_SETCURSEL,n-1,0);
                    }
                }
                if (players > 4) MoveWindow(box,104+(480/players)*i,413,480/players-5,height,FALSE);
                else MoveWindow(box,34+step*i,446,players == 2 ? 131 : step-6,height,FALSE);
            }
            ShowWindow(box,i < players ? SW_SHOW : SW_HIDE);
            if (limit() > 2) {
                HWND team = GetDlgItem(handle, team_controls[i]);
                if (players > 2 && i < players) {
                    if (players > 4) MoveWindow(team,104+(480/players)*i,446,480/players-5,team_height,FALSE);
                    else MoveWindow(team,344+(244/players)*i,446,244/players-5,team_height,FALSE);
                }
                ShowWindow(team,players > 2 && i < players ? SW_SHOW : SW_HIDE);
            }
        }
    }

    std::array<int,8> positions() const
    {
        std::array<int,8> result{};
        for (int i = 0; i < player_count(); ++i) result[i] = choice(start_controls[i]) + 1;
        return result;
    }

    int invalid_start() const
    {
        const auto values = positions();
        for (int i = 0; i < player_count(); ++i)
            if (values[i] < 1 || values[i] > start_count() ||
                std::find(values.begin(), values.begin() + i, values[i]) != values.begin() + i)
                return start_controls[i];
        return 0;
    }

    const char* start_warning() const
    {
        return player_count() > 2 ? "Choose a different start for each player" : "Choose two different start positions";
    }

    bool paint()
    {
        auto starts = positions();
        const bool swap = !role && SendDlgItemMessageA(handle,play_blue,BM_GETCHECK,0,0) == BST_CHECKED;
        const auto player_ink = swap ? blue_ink : red_ink;
        const auto ai_ink = swap ? red_ink : blue_ink;
        return screen.draw([&](Canvas c) {
            c.box(0,0,800,600,dark);
            c.box(624,0,176,600,rgb(0x121f2b));
            c.box(624,0,1,600,border);
            c.box(639,138,156,3,cyan);
            c.label(638,331,"STARTING UNITS",muted,1);
            c.label(638,391,"VEHICLES AND INFANTRY",muted,1);
            c.box(34,40,48,4,cyan);
            c.label(34,62,"BASE SETUP",paper,4);
            const int players = player_count();
            if (swap) std::swap(starts[0],starts[1]);
            if (ai_count()) {
                c.label(344,31,"AI PLAYER",muted,1);
                c.label(478,31,"INDIVIDUAL LEVEL",muted,1);
                c.label(344,85,"DEFAULT USES AI DIFFICULTY",muted,1);
                // Show each effective difficulty even when another AI is selected.
                const int common = choice(skill) + 1;
                const int active = choice(ai_player);
                for (int i = 0; i < ai_count(); ++i) {
                    const int seat = role ? settings.humans() + i : i + 1;
                    const int colour = swap && seat == 1 ? 0 : seat;
                    const int y = 454 + 15*i;
                    const int level = settings.ai_levels[i];
                    if (i == active) c.box(630,y-2,2,12,cyan);
                    c.label(638,y,offline_name[i+1],seat_ink[colour],1);
                    c.label(700,y,ai_choices[level ? level : common],level ? paper : muted,1);
                }
            }
            const bool lake = path.empty() && SendDlgItemMessageA(handle,navy,BM_GETCHECK,0,0) == BST_CHECKED;
            if (settings.river) preview_river(c,starts);
            else if (path.empty()) preview_builtin(c,starts,players,lake,strait_selected());
            else preview(c,map,ground,starts,players);
            if (players > 2) {
                const int local = role ? settings.seat - 1 : int(swap);
                c.label(34,110,role ? seat_name[local] : "VS. COMPUTER",seat_ink[local]);
                if (players > 4) {
                    c.label(34,420,"START",muted,1);
                    c.label(34,447,"TEAM 1-4",muted,1);
                    c.label(34,463,"- SOLO",muted,1);
                } else {
                    c.label(34,408,"PLAYER STARTS",muted,1);
                    c.label(344,408,"TEAMS 1-4 (- TO PLAY ALONE)",muted,1);
                }
                for (int i = 0; i < players; ++i) {
                    const int color = swap && i < 2 ? 1 - i : i;
                    const auto name = !role ? offline_name[i] : i < settings.humans() ? seat_name[i] :
                                      offline_name[i - settings.humans() + 1];
                    if (players > 4) c.label(104 + (480/players)*i,397,name,seat_ink[color],1);
                    else {
                        c.label(34 + (284/players)*i,426,name,seat_ink[color],1);
                        c.label(344 + (244/players)*i,426,name,seat_ink[color],1);
                    }
                }
            } else {
                c.label(34,110,!role ? "VS. COMPUTER" : !std::strcmp(role,"--host") ? "HOST / RED" : "JOIN / BLUE",cyan);
                c.label(34,424,role ? "RED START" : "PLAYER START",player_ink,1);
                c.label(181,424,role ? "BLUE START" : "AI START",ai_ink,1);
            }
            c.label(344,160,"STARTING CREDITS",muted,1);
            const int id = choice(money);
            if ((!role || settings.computers) && id >= 0 && id < int(std::size(credits))) {
                c.label(456,160,players > 2 ? "EACH AI" : "COMPUTER",ai_ink,1);
                c.label(528,160,std::to_string(2 * credits[id]).c_str(),ai_ink,1);
            }
            c.label(344,233,"MAP VISIBILITY",muted,1);
            c.label(344,306,role ? (players == 2 ? "UDP / COM1-4" : "UDP PORT") : "AI DIFFICULTY",muted,1);
            if (!role) c.label(478,306,"OPPONENTS",muted,1);
            else if (settings.computers) c.label(478,306,"AI DIFFICULTY",muted,1);
            c.box(344,389,241,1,border);
            if (players == 2) {
                c.label(344,410,"D DEPLOY BASE",paper,1);
                c.label(344,434,"A ARMY / TAB BASE",paper,1);
                c.label(344,458,"M MAP",paper,1);
            }
            c.box(34,511,552,1,border);
            c.label(34,553,role ? "ALL PLAYERS MUST CHOOSE THE SAME MAP AND SETTINGS" :
                                 "F6 SAVES THE CURRENT MAP AND SETTINGS",muted,1);
        });
    }

    bool accept(bool load)
    {
        const int money_id = choice(money), sight_id = choice(view), army = choice(units);
        if (money_id < 0 || money_id >= int(std::size(credits)) || sight_id < 0 || sight_id > 2 ||
            army < 0 || army > max_units) return false;
        settings.credits = credits[money_id];
        if (settings.river) settings.river_units = army;
        else settings.starting_units = army;
        settings.sight = sight_id;
        settings.resume = load;
        settings.shields = SendDlgItemMessageA(handle,shield,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.air_support = SendDlgItemMessageA(handle,air_support,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.engine_sidebar = SendDlgItemMessageA(handle,sidebar,BM_GETCHECK,0,0) == BST_CHECKED;
        if (!settings.river) {
            settings.engineers = SendDlgItemMessageA(handle,engineers,BM_GETCHECK,0,0) == BST_CHECKED;
            settings.tech_sites = !path.empty() && settings.engineers &&
                                  SendDlgItemMessageA(handle,sites_box,BM_GETCHECK,0,0) == BST_CHECKED;
            settings.strait = strait_selected();
        }
        if (!strait_selected())
            settings.naval_support = SendDlgItemMessageA(handle,navy,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.crates = SendDlgItemMessageA(handle,crates,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.defenses = SendDlgItemMessageA(handle,sentry,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.build_off_ally = SendDlgItemMessageA(handle,ally_build,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.redeploy = SendDlgItemMessageA(handle,repack,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.destroy_all = SendDlgItemMessageA(handle,eliminate,BM_GETCHECK,0,0) == BST_CHECKED;
        settings.record = SendDlgItemMessageA(handle,record,BM_GETCHECK,0,0) == BST_CHECKED;
        if (!role) {
            settings.play_blue = SendDlgItemMessageA(handle,play_blue,BM_GETCHECK,0,0) == BST_CHECKED;
        }
        if (int invalid = invalid_start()) {
            SetDlgItemTextA(handle, message, start_warning());
            SetFocus(GetDlgItem(handle, invalid));
            return false;
        }
        settings.teams.fill(0);
        if (player_count() > 2) {
            std::array<int,team_labels.size()> members{};
            for (int i = 0; i < player_count(); ++i) {
                int team = choice(team_controls[i]);
                if (team < 0 || team >= int(members.size())) return false;
                settings.teams[i] = team;
                ++members[team];
            }
            const int largest = *std::max_element(members.begin()+1, members.end());
            if (members[0] != player_count() && (largest < 2 || largest == player_count())) {
                SetDlgItemTextA(handle, message, "Choose two allies and at least one opponent");
                SetFocus(GetDlgItem(handle, team_controls[0]));
                return false;
            }
        }
        const auto selected = positions();
        if (settings.river) settings.river_swap = selected[0] == 2;
        else std::copy_n(selected.begin(), player_count(), settings.starts.begin());
        if (role) {
            char text[16]{};
            GetDlgItemTextA(handle, port, text, sizeof(text));
            settings.port = parse_port(text, settings.players == 2);
            if (!settings.port) {
                SetDlgItemTextA(handle, message, settings.players == 2 ? "Enter UDP port 1024-65535 or COM1-4" :
                                                                       "Choose a UDP port from 1024 to 65535");
                SetFocus(GetDlgItem(handle, port));
                return false;
            }
        }
        if (!role || settings.computers) {
            settings.difficulty = choice(skill);
            if (settings.difficulty < 0 || settings.difficulty > 2) return false;
        }
        return true;
    }

    static INT_PTR CALLBACK process(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* d = reinterpret_cast<Dialog*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        if (d && msg == WM_COMMAND) {
            const int id = LOWORD(w);
            if ((id == money || id == skill || id == ai_player || id == ai_level) &&
                (HIWORD(w) == CBN_SELCHANGE || HIWORD(w) == CBN_SELENDCANCEL)) {
                if (id == ai_player || id == ai_level) {
                    const int index = d->choice(ai_player), level = d->choice(ai_level);
                    if (index < 0 || index >= d->ai_count() || level < 0 || level > 3) return FALSE;
                    d->selected_ai = index;
                    if (id == ai_player)
                        SendDlgItemMessageA(hwnd,ai_level,CB_SETCURSEL,d->settings.ai_levels[index],0);
                    else d->settings.ai_levels[index] = level;
                }
                d->repaint = true;
                return TRUE;
            }
            const bool resize = !d->role && id == opponents;
            const bool team = std::find(std::begin(team_controls),std::end(team_controls),id) != std::end(team_controls);
            if ((resize || team || std::find(std::begin(start_controls), std::end(start_controls), id) != std::end(start_controls)) &&
                (HIWORD(w) == CBN_SELCHANGE || HIWORD(w) == CBN_SELENDCANCEL)) {
                if (resize) {
                    const int previous = d->player_count(), count = d->choice(opponents) + 2;
                    if (count < 2 || count > d->limit()) return FALSE;
                    d->settings.players = count;
                    d->layout_starts(previous);
                }
                SetDlgItemTextA(hwnd, message, d->invalid_start() ? d->start_warning() : "");
                d->repaint = true;
                return TRUE;
            }
            if (id == port && HIWORD(w) == EN_CHANGE && !d->invalid_start())
                SetDlgItemTextA(hwnd, message, "");
            if (HIWORD(w) == BN_CLICKED) {
                if (!d->path.empty() && (id == sites_box || id == engineers)) {
                    const bool on = SendDlgItemMessageA(hwnd,id,BM_GETCHECK,0,0) == BST_CHECKED;
                    if (id == sites_box && on)
                        SendDlgItemMessageA(hwnd,engineers,BM_SETCHECK,BST_CHECKED,0);
                    if (id == engineers && !on)
                        SendDlgItemMessageA(hwnd,sites_box,BM_SETCHECK,BST_UNCHECKED,0);
                    d->repaint = true;
                } else if (id == play_blue || id == navy || id == strait_box) {
                    if (id == navy && !d->strait_selected())
                        d->settings.naval_support = SendDlgItemMessageA(hwnd,navy,BM_GETCHECK,0,0) == BST_CHECKED;
                    if (id == strait_box) d->update_strait();
                    d->repaint = true;
                } else if (id == back || id == IDCANCEL) d->result = SetupResult::back;
                else if (id == start || id == IDOK || id == resume) {
                    if (d->accept(id == resume)) d->result = SetupResult::start;
                } else return FALSE;
                return TRUE;
            }
        }
        return OwnerDraw::Default_Dialog_Proc(hwnd, msg, w, l);
    }

    bool open()
    {
        if (!role) settings.players = std::min(player_count(),limit());
        if (!screen.frame() || player_count() < 2 || start_count() < player_count() || start_count() > 8) return false;
        handle = OwnerDraw::Begin_Dialog(258,process,0);
        if (!handle) return false;
        SetWindowLongPtrA(handle,GWLP_USERDATA,LONG_PTR(this));
        for (HWND child = GetWindow(handle,GW_CHILD); child; child = GetWindow(child,GW_HWNDNEXT))
            ShowWindow(child,SW_HIDE);
        auto place = [&](int id, int x, int y, int w, int h, const char* label = nullptr) {
            auto child = GetDlgItem(handle,id);
            if (!child) throw std::runtime_error("missing skirmish control");
            MoveWindow(child,x,y,w,h,FALSE);
            if (label) SetWindowTextA(child,label);
            ShowWindow(child,SW_SHOW);
        };
        place(1684,638,1,162,21,!role ? "Base vs. AI" :
              !std::strcmp(role,"--host") ? "Host bases" : "Join bases");
        place(start,638,198,162,37,"Start");
        place(back,638,562,162,37,"Back");
        place(resume,638,242,162,37,"Resume F6 save");
        const auto name = path.substr(path.find_last_of("/\\") + 1);
        place(1448,210,102,383,30,settings.river ? "Alder Crossing" :
              path.empty() ? "[Test] Built-in field" : name.c_str());
        place(message,20,575,590,22,"");
        auto add = [&](int id,const char* text) {
            SendDlgItemMessageA(handle,id,CB_ADDSTRING,0,LPARAM(text));
        };
        auto combo = [&](int id, int x, int y, int w, int selection) {
            const int size = int(SendDlgItemMessageA(handle,id,CB_GETCOUNT,0,0));
            // All eleven numbers fit between the sentry option and Back.
            const int row = id == units ? unit_row : 20;
            const int rows = id == units ? size : std::min(y > 400 ? 5 : 6,size);
            SendDlgItemMessageA(handle,id,CB_SETITEMHEIGHT,WPARAM(-1),23);
            SendDlgItemMessageA(handle,id,CB_SETITEMHEIGHT,0,row);
            // Set the final height before selection computes the first visible row.
            place(id,x,y,w,27 + row*rows);
            SendDlgItemMessageA(handle,id,CB_SETCURSEL,selection,0);
        };
        auto add_combo = [&](int id) {
            return CreateWindowExA(0,"ComboBox","",WS_CHILD | WS_TABSTOP |
                CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,
                0,0,0,0,handle,HMENU(id),ProgramInstance,nullptr);
        };
        int selected = 1;
        for (int i = 0; i < int(std::size(credits)); ++i) {
            add(money,std::to_string(credits[i]).c_str());
            if (credits[i] == settings.credits) selected = i;
        }
        combo(money,344,181,241,selected);
        for (auto label : {"Full map","Shroud","Fog of war"}) add(view,label);
        combo(view,344,254,241,settings.sight);
        if (role) {
            SendDlgItemMessageA(handle,port,EM_LIMITTEXT,5,0);
            place(port,344,327,settings.computers ? 118 : 241,27,port_name(settings.port).c_str());
        }
        if (ai_count()) {
            for (int i = 1; i <= 3; ++i) add(skill,ai_choices[i]);
            combo(skill,role ? 478 : 344,327,role ? 107 : 118,settings.difficulty);
            if (!add_combo(ai_player) || !add_combo(ai_level)) return false;
            for (auto label : ai_choices) add(ai_level,label);
            combo(ai_level,478,50,107,settings.ai_levels[0]);
        }
        if (!role) {
            if (!add_combo(opponents)) return false;
            for (int i = 1; i < limit(); ++i) add(opponents,std::to_string(i).c_str());
            combo(opponents,478,327,107,player_count()-2);
            if (limit() == 2) EnableWindow(GetDlgItem(handle,opponents),FALSE);
        }
        place(record,344,359,128,24,"Record game");
        SendDlgItemMessageA(handle,record,BM_SETCHECK,settings.record ? BST_CHECKED : BST_UNCHECKED,0);
        EnableWindow(GetDlgItem(handle,record),recording_available());
        auto checkbox = [&](int id, const char* label, int x, bool checked, int y = 478, int width = 143) {
            HWND box = CreateWindowExA(0,"Button",label,WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                       x,y,width,24,handle,HMENU(id),ProgramInstance,nullptr);
            if (!box) return false;
            SendMessageA(box,BM_SETCHECK,checked ? BST_CHECKED : BST_UNCHECKED,0);
            return true;
        };
        if (!checkbox(engineers,"Engineers",role ? 475 : 478,settings.river || settings.engineers,role ? 478 : 359)) return false;
        if (!checkbox(shield,"Building shield",role ? 34 : 181,settings.shields)) return false;
        if (!checkbox(air_support,"Enable aircraft",role ? 181 : 34,settings.air_support)) return false;
        if (!role && !checkbox(play_blue,"Play as blue",328,settings.play_blue)) return false;
        if (!checkbox(sidebar,"Game sidebar",role ? 328 : 475,settings.engine_sidebar)) return false;
        if (!checkbox(repack,"Redeploy MCV",34,settings.redeploy,523)) return false;
        if (!checkbox(eliminate,"Destroy all",181,settings.destroy_all,523)) return false;
        if (!checkbox(crates,"Bonus crates",328,settings.crates,523)) return false;
        if (!checkbox(navy,"Enable navy",475,settings.naval_support,523)) return false;
        // Align with the field name, clear of the starting units drop-down.
        if (path.empty() && !settings.river &&
            !checkbox(strait_box,"Strait",638,settings.strait && settings.can_use_strait(path),105,156)) return false;
        if (!checkbox(sentry,"Enable sentry",638,settings.defenses,298)) return false;
        if (!add_combo(units)) return false;
        for (int n = 0; n <= max_units; ++n) add(units,std::to_string(n).c_str());
        combo(units,638,350,148,settings.army_size());
        // Alliances can also be formed during play.
        if (!checkbox(ally_build,"Build off allies",638,settings.build_off_ally,421,156)) return false;
        const int count = start_count();
        const int players = player_count();
        auto river_positions = BaseOptions{}.starts;
        if (settings.river_swap) std::swap(river_positions[0],river_positions[1]);
        auto& positions = settings.river ? river_positions : settings.starts;
        for (int i = 0; i < players; ++i) {
            if ((path.empty() && !settings.river) || positions[i] < 1 || positions[i] > count ||
                std::find(positions.begin(),positions.begin()+i,positions[i]) != positions.begin()+i) {
                positions = BaseOptions{}.starts;
                break;
            }
        }
        for (int i = 0; i < limit(); ++i) {
            const int id = start_controls[i];
            if (i >= 2 && !add_combo(id)) return false;
            for (int n = 1; n <= count; ++n) add(id,std::to_string(n).c_str());
            combo(id,34,446,131,positions[i]-1);
            if (path.empty() && !settings.river) EnableWindow(GetDlgItem(handle,id),FALSE);
            if (limit() > 2) {
                const int team = team_controls[i];
                if (!add_combo(team)) return false;
                for (const auto& label : team_labels) add(team,label.number);
                combo(team,344,446,70,settings.teams[i]);
            }
        }
        // External fields leave the built-in strait's spot free. Create this
        // control last to retain the existing keyboard order.
        if ((settings.river || !path.empty()) && !checkbox(sites_box,"Tech sites",638,
                settings.river || (settings.engineers && settings.tech_sites),105,156)) return false;
        if (settings.river) {
            EnableWindow(GetDlgItem(handle,engineers),FALSE);
            EnableWindow(GetDlgItem(handle,sites_box),FALSE);
        }
        layout_starts(players);
        if (!paint()) return false;
        OwnerDraw::Display_Dialog(handle);
        SetFocus(GetDlgItem(handle,start));
        return window::repaint();
    }

    bool simulate(int button)
    {
        auto click = [&](int id) {
            auto item = GetDlgItem(handle,id);
            RECT rect{};
            if (!item || !GetClientRect(item,&rect)) return false;
            POINT middle{rect.right/2,rect.bottom/2};
            return ClientToScreen(item,&middle) && ScreenToClient(MainWindow,&middle) && events::push_click(middle);
        };
        auto last_row = [&](int id) {
            if (!click(id)) return false;
            Windows_Message_Handler();
            RECT rows{};
            if (!SendDlgItemMessageA(handle,id,CB_GETDROPPEDSTATE,0,0) ||
                !SendDlgItemMessageA(handle,id,CB_GETDROPPEDCONTROLRECT,0,LPARAM(&rows))) return false;
            POINT last{(rows.left + rows.right)/2,rows.bottom - 10};
            if (!ScreenToClient(MainWindow,&last) || !events::push_click(last)) return false;
            Windows_Message_Handler();
            return !SendDlgItemMessageA(handle,id,CB_GETDROPPEDSTATE,0,0);
        };
        auto check_ai = [&] {
            HWND box = GetDlgItem(handle,ai_player), level = GetDlgItem(handle,ai_level);
            if (!ai_count()) return !box && !level;
            const int index = choice(ai_player);
            return IsWindowVisible(box) && IsWindowVisible(level) && IsWindowEnabled(level) &&
                   bool(IsWindowEnabled(box)) == (ai_count() > 1) &&
                   SendMessageA(box,CB_GETCOUNT,0,0) == ai_count() && SendMessageA(level,CB_GETCOUNT,0,0) == 4 &&
                   index >= 0 && index < ai_count() && choice(ai_level) == settings.ai_levels[index];
        };
        auto press = [&](int id, SDL_Scancode key) {
            SetFocus(GetDlgItem(handle,id));
            if (!events::push_key(key)) return false;
            Windows_Message_Handler();
            return result == SetupResult::pending && check_ai();
        };
        if (!check_ai()) return false;
        const auto sites = GetDlgItem(handle,sites_box);
        if (settings.river) {
            for (int id : {engineers,sites_box}) {
                HWND item = GetDlgItem(handle,id);
                if (!item || !IsWindowVisible(item) || IsWindowEnabled(item) ||
                    SendMessageA(item,BM_GETCHECK,0,0) != BST_CHECKED) return false;
            }
            if (GetDlgItem(handle,strait_box) || strait_selected() || choice(units) != 1 ||
                choice(red) != 0 || choice(blue) != 1) return false;
            if (button == start && (!press(units,SDL_SCANCODE_HOME) || choice(units) != 0 ||
                !press(red,SDL_SCANCODE_END) || !invalid_start() || !press(blue,SDL_SCANCODE_HOME) ||
                invalid_start() || choice(red) != 1 || choice(blue) != 0)) return false;
            return click(button);
        }
        if (bool(sites) != !path.empty()) return false;
        if (button == sites_box) {
            auto selected = [&](int id) {
                return SendDlgItemMessageA(handle,id,BM_GETCHECK,0,0) == BST_CHECKED;
            };
            auto toggle = [&](int id, bool engineers_on, bool sites_on) {
                if (!click(id)) return false;
                Windows_Message_Handler();
                return result == SetupResult::pending && selected(engineers) == engineers_on &&
                       selected(sites_box) == sites_on;
            };
            if (!IsWindowVisible(sites) || !IsWindowEnabled(sites) ||
                GetDlgItem(handle,strait_box) || strait_selected() || selected(navy) != settings.naval_support ||
                selected(engineers) != settings.engineers || selected(sites_box) != settings.tech_sites) return false;
            if (!settings.tech_sites && !toggle(sites_box,true,true)) return false;
            // Turning sites off leaves engineers available. Disabling
            // engineers clears both, and restoring them alone leaves sites off.
            return toggle(sites_box,true,false) && toggle(sites_box,true,true) &&
                   toggle(engineers,false,false) && toggle(engineers,true,false) &&
                   toggle(sites_box,true,true) && click(start);
        }
        if (ai_count() >= 6) {
            // Pick the last computer and cancel changes in both lists. Neither
            // action should affect any human slot, nor a different computer.
            // The last row covers the credits control underneath the list.
            const int initial_credits = choice(money);
            if (!last_row(ai_player) || !check_ai() || choice(ai_player) != ai_count()-1 ||
                choice(money) != initial_credits ||
                !press(ai_level,SDL_SCANCODE_END) || choice(ai_level) != 3 ||
                !press(ai_level,SDL_SCANCODE_F4) || !press(ai_level,SDL_SCANCODE_HOME) ||
                choice(ai_level) != 0 || !press(ai_level,SDL_SCANCODE_ESCAPE) || choice(ai_level) != 3 ||
                !press(ai_player,SDL_SCANCODE_F4) || !press(ai_player,SDL_SCANCODE_HOME) ||
                choice(ai_level) != 0 || !press(ai_player,SDL_SCANCODE_ESCAPE) || choice(ai_level) != 3 ||
                !press(ai_player,SDL_SCANCODE_HOME) || !press(ai_level,SDL_SCANCODE_DOWN) ||
                !press(ai_player,SDL_SCANCODE_DOWN) || !press(ai_level,SDL_SCANCODE_DOWN) ||
                !press(ai_level,SDL_SCANCODE_DOWN) || !press(ai_player,SDL_SCANCODE_END) ||
                choice(ai_level) != 3 || !paint()) return false;
        }
        auto ally = GetDlgItem(handle,ally_build);
        auto checked = [&] { return SendMessageA(ally,BM_GETCHECK,0,0) == BST_CHECKED; };
        if (!IsWindowVisible(ally) || !IsWindowEnabled(ally) || checked() != settings.build_off_ally) return false;
        const auto crossing = GetDlgItem(handle,strait_box);
        if (bool(crossing) != path.empty()) return false;
        const bool normal_navy = settings.naval_support;
        auto check_strait = [&](bool selected) {
            const bool fleet = SendDlgItemMessageA(handle,navy,BM_GETCHECK,0,0) == BST_CHECKED;
            return (!crossing || (bool(IsWindowVisible(crossing)) == (player_count() == 2) &&
                                  bool(IsWindowEnabled(crossing)) == (player_count() == 2))) &&
                   strait_selected() == selected && bool(IsWindowEnabled(GetDlgItem(handle,navy))) == !selected &&
                   fleet == (normal_navy || selected);
        };
        if (!check_strait(crossing && player_count() == 2 && settings.strait)) return false;
        if (role && (button == strait_box || button == back)) {
            repaint = false;
            if (!crossing || player_count() != 2 || !click(strait_box)) return false;
            Windows_Message_Handler();
            if (!check_strait(!settings.strait) || !repaint || !paint()) return false;
            return click(button == back ? back : start);
        }
        if (!IsWindowVisible(GetDlgItem(handle,units)) || choice(units) != settings.starting_units ||
            SendDlgItemMessageA(handle,units,CB_GETTOPINDEX,0,0) != 0 ||
            SendDlgItemMessageA(handle,units,CB_GETCOUNT,0,0) != max_units + 1) return false;
        if (role) {
            const auto valid_port = serial_port(settings.port) ? port_name(settings.port) : "35123";
            SetDlgItemTextA(handle,port,"65536");
            SendDlgItemMessageA(handle,start,BM_CLICK,0,0);
            if (result != SetupResult::pending || GetFocus() != GetDlgItem(handle,port)) return false;
            SetDlgItemTextA(handle,port,valid_port.c_str());
        } else {
            const int initial = player_count();
            // Adding an opponent must restore the original navy choice. Going
            // back to one opponent should restore the pending field selection.
            const bool test_strait = crossing && initial == 2;
            if (test_strait && !settings.strait) SendMessageA(crossing,BM_CLICK,0,0);
            for (int count : {limit(), 2, initial}) {
                SendDlgItemMessageA(handle,opponents,CB_SETCURSEL,count-2,0);
                SendMessageA(handle,WM_COMMAND,MAKEWPARAM(opponents,CBN_SELCHANGE),LPARAM(GetDlgItem(handle,opponents)));
                if (player_count() != count || invalid_start() || !check_ai() ||
                    !check_strait(test_strait && count == 2)) return false;
                for (int i = 0; i < limit(); ++i)
                    if (bool(IsWindowVisible(GetDlgItem(handle,start_controls[i]))) != (i < count)) return false;
            }
            if (test_strait && !settings.strait) SendMessageA(crossing,BM_CLICK,0,0);
            if (!check_strait(test_strait && settings.strait)) return false;
            if (test_strait && button == resume && !settings.strait && !normal_navy) {
                // Turning the strait off must keep a navy selected manually.
                SendDlgItemMessageA(handle,navy,BM_CLICK,0,0);
                SendMessageA(crossing,BM_CLICK,0,0);
                SendMessageA(crossing,BM_CLICK,0,0);
                if (SendDlgItemMessageA(handle,navy,BM_GETCHECK,0,0) != BST_CHECKED) return false;
                SendDlgItemMessageA(handle,navy,BM_CLICK,0,0);
                if (!check_strait(false)) return false;
            }
            SendDlgItemMessageA(handle,skill,CB_SETCURSEL,2,0);
            SendDlgItemMessageA(handle,play_blue,BM_CLICK,0,0);
        }
        if (player_count() > 2) {
            const auto original = settings.teams;
            for (int i = 0; i < player_count(); ++i) {
                const int id = team_controls[i];
                if (!IsWindowVisible(GetDlgItem(handle,id)) || choice(id) != original[i] ||
                    SendDlgItemMessageA(handle,id,CB_GETCOUNT,0,0) != 5) return false;
                SendDlgItemMessageA(handle,id,CB_SETCURSEL,player_count() == 8 ? 4 : 1,0);
            }
            auto rejected = [&] {
                SendDlgItemMessageA(handle,start,BM_CLICK,0,0);
                return result == SetupResult::pending && GetFocus() == GetDlgItem(handle,team_controls[0]);
            };
            if (!rejected()) return false; // Everyone on the same team.
            if (player_count() == 4) {
                for (int i = 0; i < 4; ++i) SendDlgItemMessageA(handle,team_controls[i],CB_SETCURSEL,i+1,0);
                if (!rejected()) return false; // Four singletons are not an alliance.
            }
            for (int i = 0; i < player_count(); ++i)
                SendDlgItemMessageA(handle,team_controls[i],CB_SETCURSEL,original[i],0);
            if (player_count() == 8 && ai_count()) {
                // Finish two pairs in the last AI slots. The expanded list
                // must expose team 4, below the checkboxes, without scrolling.
                const int a = team_controls[6], b = team_controls[7];
                if (!last_row(b) || choice(b) != 4 ||
                    !press(b,SDL_SCANCODE_F4) || !press(b,SDL_SCANCODE_UP) || choice(b) != 3 ||
                    !press(b,SDL_SCANCODE_ESCAPE) || choice(b) != 4 ||
                    !press(a,SDL_SCANCODE_END) || !press(a,SDL_SCANCODE_UP) || choice(a) != 3) return false;
            }
        }
        if (!settings.air_support) SendDlgItemMessageA(handle,air_support,BM_CLICK,0,0);
        if (!settings.shields) SendDlgItemMessageA(handle,shield,BM_CLICK,0,0);
        if (!settings.engine_sidebar) SendDlgItemMessageA(handle,sidebar,BM_CLICK,0,0);
        SendDlgItemMessageA(handle,money,CB_SETCURSEL,3,0);
        SendDlgItemMessageA(handle,view,CB_SETCURSEL,2,0);
        // Use the mouse for two-player matches and keep the default in larger matches.
        if (player_count() == 2 && !settings.defenses) {
            if (!click(sentry)) return false;
            Windows_Message_Handler();
            if (SendDlgItemMessageA(handle,sentry,BM_GETCHECK,0,0) != BST_CHECKED) return false;
        }
        if (player_count() == 2 && !role && button != resume) {
            if (button == back) {
                // Changing the only AI with the mouse and leaving via Back
                // must discard the change, just like the other base settings.
                if (!last_row(ai_level) || !check_ai() || choice(ai_level) != 3) return false;
            }
            if (crossing && !settings.strait) {
                repaint = false;
                if (!click(strait_box)) return false;
                Windows_Message_Handler();
                if (!check_strait(true) || !repaint || !paint()) return false;
            }
            if (!click(units)) return false;
            Windows_Message_Handler();
            RECT drop{}, cancel{};
            auto box = GetDlgItem(handle,units);
            if (!SendMessageA(box,CB_GETDROPPEDSTATE,0,0) ||
                !SendMessageA(box,CB_GETDROPPEDCONTROLRECT,0,LPARAM(&drop)) ||
                !GetWindowRect(GetDlgItem(handle,back),&cancel) || drop.bottom > cancel.top) return false;
            // The fourth row covers the checkbox. The open list must get
            // this click without changing the alliance option underneath.
            if (GetCapture() != box || !click(ally_build)) return false;
            Windows_Message_Handler();
            if (choice(units) != 3 || checked() != settings.build_off_ally || !click(units)) return false;
            Windows_Message_Handler();
            POINT last{(drop.left + drop.right)/2,drop.bottom - unit_row/2};
            if (!ScreenToClient(MainWindow,&last) || !events::push_click(last)) return false;
            Windows_Message_Handler();
            if (choice(units) != max_units || SendMessageA(box,CB_GETDROPPEDSTATE,0,0)) return false;
        }
        if (player_count() == 2 && button != resume && !settings.build_off_ally) {
            if (!click(ally_build)) return false;
            Windows_Message_Handler();
            if (!checked()) return false;
        }
        return click(button);
    }

    SetupResult run(int button)
    {
        if (!open() || (button && !simulate(button))) return SetupResult::error;
        const auto began = SDL_GetTicks();
        while (MainWindow && IsWindowVisible(handle) && result == SetupResult::pending) {
            Windows_Message_Handler();
            if (auto* music = audio::Library::current()) music->poll();
            if (repaint && result == SetupResult::pending) {
                if (!paint() || !window::repaint()) return SetupResult::error;
                repaint = false;
            }
            if (button && SDL_GetTicks() - began > 2000) return SetupResult::error;
            if (result == SetupResult::pending) SDL_Delay(8);
        }
        if (!MainWindow) return SetupResult::leave;
        return result == SetupResult::pending ? SetupResult::back : result;
    }
};
} // namespace

std::vector<std::string> BaseOptions::arguments(const std::string& field, const char* role) const
{
    std::vector<std::string> args{"--base-battle","--credits",std::to_string(credits)};
    // The river preset supplies its own map, engineers, sites and one
    // starting unit. Pass zero explicitly when the player wants none.
    if (river) args.emplace_back("--river");
    if (army_size() != (river ? 1 : 0))
        args.insert(args.end(),{"--starting-units",std::to_string(army_size())});
    if (role) {
        args.insert(args.end(),{role,serial_port(port) ? "--serial" : "--port",port_name(port)});
        if (players > 2)
            args.insert(args.end(),{"--players",std::to_string(players),"--seat",std::to_string(seat)});
        if (computers)
            args.insert(args.end(),{"--computers",std::to_string(computers),"--difficulty",levels[difficulty]});
        if (air_support) args.emplace_back("--air-support");
        if (resume) args.emplace_back("--resume");
    } else {
        args.insert(args.end(),{"--difficulty",levels[difficulty]});
        if (players > 2) args.insert(args.end(),{"--players",std::to_string(players)});
        if (air_support) args.emplace_back("--air-support");
        if (resume) args.emplace_back("--resume");
        else if (play_blue) args.insert(args.end(),{"--side","blue"});
    }
    const int count = ai_count(role);
    if (std::any_of(ai_levels.begin(),ai_levels.begin()+count,[](int n) { return n != 0; })) {
        args.emplace_back("--ai-levels");
        for (int i = 0; i < count; ++i)
            args.emplace_back(ai_levels[i] ? levels[ai_levels[i]-1] : "default");
    }
    if (players > 2 && std::any_of(teams.begin(), teams.begin()+players, [](int t) { return t != 0; })) {
        args.emplace_back("--teams");
        for (int i = 0; i < players; ++i) args.push_back(std::to_string(teams.at(i)));
    }
    const bool divided = strait && can_use_strait(field);
    if (divided) args.emplace_back("--strait");
    if (naval_support || divided) args.emplace_back("--naval-support");
    if (redeploy) args.emplace_back("--redeploy");
    if (destroy_all) args.emplace_back("--destroy-all");
    if (crates) args.emplace_back("--crates");
    if (defenses) args.emplace_back("--defenses");
    if (build_off_ally) args.emplace_back("--build-off-ally");
    if (shields) args.emplace_back("--shields");
    if (!river && engineers) {
        args.emplace_back("--engineers");
        if (tech_sites && !field.empty()) args.emplace_back("--tech-sites");
    }
    if (engine_sidebar) args.emplace_back("--engine-sidebar");
    if (sight) args.emplace_back(sight == 1 ? "--shroud" : "--fog");
    if (river && river_swap) args.insert(args.end(),{"--starts","2","1"});
    if (!field.empty()) {
        args.insert(args.end(),{"--battlefield",file_argument(field),"--starts"});
        for (int i = 0; i < players; ++i) args.push_back(std::to_string(starts.at(i)));
    }
    return args;
}

SetupResult base_dialog(BaseOptions& settings, const std::string& field, const char* role, int button)
{
    try {
        const int players = settings.players;
        if (players < 2 || players > int(std::size(start_controls))) return SetupResult::error;
        if (settings.river && (!role || !field.empty() || players != 2 || settings.computers))
            return SetupResult::error;
        if (settings.army_size() < 0 || settings.army_size() > max_units) return SetupResult::error;
        if (std::any_of(settings.ai_levels.begin(),settings.ai_levels.end(),
                        [](int n) { return n < 0 || n > 3; })) return SetupResult::error;
        if (settings.computers < 0 || settings.humans() < 2 || (!role && settings.computers)) return SetupResult::error;
        if (role && players > 2 && (settings.seat < 1 || settings.seat > settings.humans() ||
                (settings.seat == 1) != !std::strcmp(role,"--host"))) return SetupResult::error;
        Dialog dialog{settings,role,field,field.empty() ? Landscape{} : load_landscape(field.c_str())};
        auto result = dialog.run(button);
        if (result == SetupResult::start) settings = dialog.settings;
        return result;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"ra2: base setup failed: %s\n",e.what());
        return SetupResult::error;
    }
}

bool exercise_base_dialog()
{
    static_assert(std::string_view(team_label(0).number) == "-");
    static_assert(std::string_view(team_label(3).name) == "TEAM 3");
    static_assert(std::string_view(team_label(4).name) == "TEAM 4");
    static_assert(std::string_view(team_label(4).number) == "4");
    for (const char* role : {"--host","--join"}) {
        const bool host = !std::strcmp(role,"--host");
        BaseOptions river;
        river.river = river.strait = true;
        river.starting_units = 4;
        if (!host) {
            river.port = 3;
            river.seat = 2;
        }
        if (base_dialog(river,{},role,host ? start : resume) != SetupResult::start) return false;
        std::vector<std::string> expected{"--base-battle","--credits","10000","--river"};
        if (host) expected.insert(expected.end(),{"--starting-units","0",role,"--port","43317","--starts","2","1"});
        else expected.insert(expected.end(),{role,"--serial","COM3","--resume"});
        if (river.arguments({},role) != expected || river.engineers || river.tech_sites ||
            !river.strait || river.river_swap != host || river.starts != BaseOptions{}.starts ||
            river.starting_units != 4) return false;
        river.players = 3;
        if (base_dialog(river,{},role,start) != SetupResult::error) return false;
    }
    BaseOptions options;
    if (base_dialog(options,{},nullptr,back) != SetupResult::back || options.credits != 10000 ||
        options.defenses || options.build_off_ally || options.strait || options.naval_support ||
        options.tech_sites || options.starting_units != 0 || options.ai_levels[0] != 0) return false;
    // Use two preview markers in memory. The dialog only needs their
    // positions to test a field chosen from disk, including a serial guest.
    const std::string field = "sites.map";
    for (const char* role : std::array<const char*,3>{nullptr,"--host","--join"}) {
        BaseOptions external;
        external.strait = true; // A previous built-in field must not override the selected map.
        external.engineers = role != nullptr;
        external.tech_sites = role && !std::strcmp(role,"--join");
        if (external.tech_sites) external.port = 1;
        Dialog dialog{external,role,field,{},{}};
        dialog.map.starts = {{13,18},{22,20}};
        if (dialog.run(sites_box) != SetupResult::start || !dialog.settings.tech_sites ||
            dialog.settings.strait || dialog.settings.naval_support ||
            !dialog.settings.engineers || dialog.settings.port != external.port) return false;
        auto plain = dialog.settings;
        plain.tech_sites = false;
        if (dialog.settings.arguments({},role) != plain.arguments({},role)) return false;
        auto expected = plain.arguments(field,role);
        const auto it = std::find(expected.begin(),expected.end(),"--engineers");
        if (it == expected.end() || std::find(expected.begin(),expected.end(),"--tech-sites") != expected.end())
            return false;
        expected.insert(it + 1,"--tech-sites");
        if (dialog.settings.arguments(field,role) != expected) return false;
    }
    if (base_dialog(options,{},nullptr,resume) != SetupResult::start ||
        options.arguments({},nullptr) != std::vector<std::string>{
            "--base-battle","--credits","20000","--difficulty","hard","--air-support","--resume","--defenses","--shields","--engine-sidebar","--fog"}) return false;
    if (!options.play_blue || !options.air_support || !options.shields) return false;
    options.starting_units = 1;
    for (auto role : {"--host","--join"}) {
        if (base_dialog(options,{},role,start) != SetupResult::start || options.resume ||
            options.arguments("-field.map",role) != std::vector<std::string>{
                "--base-battle","--credits","20000","--starting-units","1",role,"--port","35123",
                "--air-support","--defenses","--build-off-ally","--shields","--engine-sidebar","--fog",
                "--battlefield","./-field.map","--starts","1","2"}) return false;
    }
    BaseOptions cable;
    cable.port = 1;
    if (base_dialog(cable,{},"--join",start) != SetupResult::start ||
        cable.arguments({},"--join") != std::vector<std::string>{
            "--base-battle","--credits","20000","--join","--serial","COM1","--air-support","--defenses",
            "--build-off-ally","--shields","--engine-sidebar","--fog"}) return false;
    for (auto role : {"--host","--join"}) {
        BaseOptions sea;
        const bool serial = !std::strcmp(role,"--join");
        if (serial) sea.port = 1;
        sea.record = true;
        std::vector<std::string> expected{
            "--base-battle","--credits","10000",role,serial ? "--serial" : "--port",
            serial ? "COM1" : "43317","--strait","--naval-support"};
        if (base_dialog(sea,{},role,strait_box) != SetupResult::start ||
            !sea.strait || sea.naval_support || !sea.record || sea.arguments({},role) != expected) return false;
        // Toggling off and cancelling preserves the previous map and recording choice.
        if (!serial && (base_dialog(sea,{},role,back) != SetupResult::back ||
                        sea.arguments({},role) != expected || !sea.record)) return false;
        sea.resume = true;
        expected.insert(expected.end()-2,"--resume");
        if (sea.arguments({},role) != expected) return false;
    }
    for (int count : {3, 4, 5, 8}) {
        BaseOptions group;
        group.players = count;
        group.engineers = true;
        std::vector<std::string> expected{
            "--base-battle","--credits","20000","--difficulty","hard","--players",std::to_string(count),
            "--air-support","--side","blue"};
        if (count == 8) {
            group.teams = {1,2,3,4,1,2,0,0};
            expected.insert(expected.end(),{"--ai-levels","easy","normal","default","default","default","default","hard"});
            expected.insert(expected.end(),{"--teams","1","2","3","4","1","2","3","4"});
        }
        expected.insert(expected.end(),{"--shields","--engineers","--engine-sidebar","--fog"});
        if (base_dialog(group,{},nullptr,start) != SetupResult::start || group.arguments({},nullptr) != expected)
            return false;
        // Playing as blue did not reorder the AIs. Reopening with only human
        // seats must not send any AI settings from the previous game.
        group.seat = count;
        group.teams.fill(0);
        group.strait = true;
        if (base_dialog(group,{},"--join",start) != SetupResult::start || group.strait ||
            group.arguments({},"--join") != std::vector<std::string>{
                "--base-battle","--credits","20000","--join","--port","35123",
                "--players",std::to_string(count),"--seat",std::to_string(count),"--air-support","--shields","--engineers","--engine-sidebar","--fog"}) return false;
    }
    BaseOptions mixed;
    mixed.players = 8;
    mixed.computers = 6;
    mixed.seat = 2;
    mixed.teams = {1,2,3,4,1,2,0,0};
    mixed.difficulty = 0;
    mixed.starting_units = 6;
    mixed.build_off_ally = true;
    if (base_dialog(mixed,{},"--join",start) != SetupResult::start ||
        mixed.arguments({},"--join") != std::vector<std::string>{
            "--base-battle","--credits","20000","--starting-units","6","--join","--port","35123",
            "--players","8","--seat","2","--computers","6","--difficulty","easy",
            "--air-support","--ai-levels","easy","normal","default","default","default","hard",
            "--teams","1","2","3","4","1","2","3","4",
            "--build-off-ally","--shields","--engine-sidebar","--fog"}) return false;
    auto fewer = mixed;
    fewer.players = 4;
    fewer.computers = 2;
    fewer.seat = 1;
    fewer.teams = {4,3,4,0};
    if (base_dialog(fewer,{},"--host",resume) != SetupResult::start ||
        fewer.ai_levels != mixed.ai_levels ||
        fewer.arguments({},"--host") != std::vector<std::string>{
            "--base-battle","--credits","20000","--starting-units","6","--host","--port","35123",
            "--players","4","--seat","1","--computers","2","--difficulty","easy",
            "--air-support","--resume","--ai-levels","easy","normal",
            "--teams","4","3","4","0",
            "--build-off-ally","--shields","--engine-sidebar","--fog"}) return false;
    fewer.ai_levels[0] = fewer.ai_levels[1] = 0;
    const auto inherited = fewer.arguments({},"--host");
    if (std::find(inherited.begin(),inherited.end(),"--ai-levels") != inherited.end()) return false;
    mixed.seat = 3;
    if (base_dialog(mixed,{},"--join",start) != SetupResult::error) return false;
    BaseOptions paired;
    paired.players = 4;
    paired.naval_support = paired.redeploy = paired.destroy_all = paired.crates = true;
    paired.teams = {1,2,1,2};
    for (const char* role : {static_cast<const char*>(nullptr),"--host"}) {
        if (base_dialog(paired,{},role,start) != SetupResult::start) return false;
        const auto args = paired.arguments({},role);
        const std::vector<std::string> teams{"--teams","1","2","1","2","--naval-support","--redeploy","--destroy-all","--crates"};
        if (std::search(args.begin(),args.end(),teams.begin(),teams.end()) == args.end()) return false;
    }
    options.play_blue = options.air_support = false;
    if (base_dialog(options,{},nullptr,start) != SetupResult::start || !options.play_blue || options.resume ||
        !options.strait || options.naval_support ||
        options.arguments({},nullptr) != std::vector<std::string>{
            "--base-battle","--credits","20000","--starting-units","10","--difficulty","hard",
            "--air-support","--side","blue","--strait","--naval-support","--defenses","--build-off-ally",
            "--shields","--engine-sidebar","--fog"}) return false;
    // Reusing these settings on a different field must not enable either
    // the strait or its automatic navy.
    auto normal = options;
    normal.strait = false;
    for (const char* role : std::array<const char*,3>{nullptr,"--host","--join"})
        if (options.arguments("other.map",role) != normal.arguments("other.map",role)) return false;
    options.players = normal.players = 3;
    for (const char* role : std::array<const char*,3>{nullptr,"--host","--join"})
        if (options.arguments({},role) != normal.arguments({},role)) return false;
    return true;
}
} // namespace ra2::game
