// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <unistd.h>
#include "always.h"
#include "replay_dialog.h"
#include "mission_examples.h"
#include "file_picker.h"
#include <strings.h>
#include "input_events.h"
#include "msgloop.h"
#include "screen.h"
#include "windlg.h"
#include "../audio/library.h"
#include "../font/localization.h"
#include <commctrl.h>

namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void End_Dialog(HWND);
int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Display_Dialog(HWND);
}

namespace ra2::game {
namespace {
namespace fs = std::filesystem;
using namespace pixels;
using Args = std::vector<std::string>;
constexpr int list = 1860, play = 1861, back = 1670, title = 1036, hint = 1685, browse = 17250;

fs::path directory()
{
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path folder;
    if (data && *data) folder = data;
    else if (home && *home) folder = fs::path(home) / ".local/share";
    return folder.is_absolute() ? folder / "ra2-decomp/replays" : fs::path{};
}

struct Replay {
    std::string path;
    const char* mode = nullptr;
    std::string_view argument;
    fs::file_time_type date{};
    bool generated = false;
};

// Read only the bounded header written by trial_record.py. Its labels
// never supply commands or file names. Full validation belongs to the
// launcher, which also compares the map and the recording's checksum.
bool describe(const fs::path& path, Replay& replay)
{
    std::error_code error;
    if (!fs::is_regular_file(fs::symlink_status(path,error))) return false;
    std::ifstream file(path,std::ios::binary);
    char magic[64], line[4098];
    if (!file.getline(magic,sizeof(magic)) || std::string_view(magic) != "RA2 Linux trial replay 1" ||
        !file.getline(line,sizeof(line))) return false;
    std::string_view meta(line);
    if (meta.size() < 2 || meta.size() > 4095 || meta.size() + 1 != std::size_t(file.gcount()) ||
        meta.front() != '{' || meta.back() != '}') return false;
    // The writer sorts keys. Both ai_levels and build_off_ally can precede
    // bytes. Recognize the field independently of its position.
    constexpr std::string_view key = "\"bytes\":";
    const auto offset = meta.find(key);
    if (offset == meta.npos || (offset != 1 && meta[offset-1] != ',') ||
        meta.find(key, offset + key.size()) != meta.npos) return false;
    int size;
    auto number = std::from_chars(line + offset + key.size(),line + meta.size(),size);
    if (number.ec != std::errc{} || size <= 0 || number.ptr == line + meta.size() || *number.ptr != ',' ||
        fs::file_size(path,error) != std::uintmax_t(file.tellg()) + size) return false;
    const char* mode = nullptr;
    if (meta.find(",\"kind\":\"solo\",") != meta.npos) mode = "Solo trial";
    if (meta.find(",\"kind\":\"skirmish\",") != meta.npos) mode = "Skirmish";
    if (meta.find(",\"kind\":\"production\",") != meta.npos) mode = "Factory trial";
    if (meta.find(",\"kind\":\"flight\",") != meta.npos) mode = "Flight trial";
    if (meta.find(",\"kind\":\"naval\",") != meta.npos) mode = "Naval trial";
    if (meta.find(",\"kind\":\"base\",") != meta.npos) mode = "Base vs. AI";
    if (meta.find(",\"kind\":\"airbase\",") != meta.npos) mode = "Air battle";
    if (meta.find(",\"kind\":\"scenario\",") != meta.npos) {
        mode = "Custom mission";
        for (const auto& sample : examples)
            if (meta.find(std::string(",\"example\":\"") + sample.id + "\",") != meta.npos) mode = sample.title;
    }
    std::string_view argument;
    if (meta.find(",\"lan\":{") != meta.npos) mode = "Multiplayer replay";
    if (meta.find(",\"starts\":[") != meta.npos) {
        if (meta.find(",\"river\":true,") == meta.npos) argument = "--battlefield";
        else mode = "Alder Crossing";
    }
    else if (meta.find(",\"starts\":null") == meta.npos) return false;
    if (meta.find(",\"custom\":true,") != meta.npos) argument = "--scenario";
    if (meta.find(",\"campaign\":\"pair\",") != meta.npos) mode = "Training campaign";
    if (meta.find(",\"campaign\":\"sample\",") != meta.npos) mode = "Three missions / Crossing";
    if (meta.find(",\"campaign\":\"custom\",") != meta.npos) {
        mode = "Custom campaign";
        argument = "--campaign";
    }
    if (!mode) return false;
    // Offer automatic selection only for a battlefield. The launcher
    // validates the settings, location and contents before opening the game.
    bool generated = argument == "--battlefield" && meta.find(",\"generated_map\":[") != meta.npos;
    replay = {path.string(),mode,argument,fs::last_write_time(path,error),generated};
    return !error;
}

using Replays = std::vector<Replay>;

bool collect(const fs::path& folder, Replays& replays)
{
    if (folder.empty()) return false;
    std::error_code error;
    fs::directory_iterator it(folder,error), end;
    if (error == std::errc::no_such_file_or_directory) return true;
    for (; !error && it != end; it.increment(error)) {
        Replay entry;
        if (!strcasecmp(it->path().extension().c_str(), ".rec") && describe(it->path(),entry))
            replays.push_back(std::move(entry));
    }
    std::sort(replays.begin(),replays.end(),[](const Replay& a, const Replay& b) {
        return a.date != b.date ? a.date > b.date : a.path > b.path;
    });
    return !error;
}

struct Dialog {
    const Replays& files;
    const Entries& maps;
    const Entries& campaigns;
    Screen screen{800,600};
    HWND handle = nullptr;
    SetupResult result = SetupResult::pending;
    int recording = 0, map = 0, campaign = 0, generated_map = 0;
    Entries personal;
    bool choosing_map = false, browsing = false;

    bool needs_campaign() const
    {
        return std::size_t(recording) < files.size() && files[recording].argument == "--campaign";
    }
    bool generated() const
    {
        return std::size_t(recording) < files.size() && files[recording].generated;
    }
    const Entries& sources() const { return needs_campaign() ? campaigns : generated() ? personal : maps; }
    int& selected() { return needs_campaign() ? campaign : generated() ? generated_map : map; }
    const char* prompt() const { return needs_campaign() ? "Choose campaign" : "Choose map"; }

    ~Dialog() { if (handle) OwnerDraw::End_Dialog(handle); }

    void update()
    {
        int n = SendDlgItemMessageA(handle,list,LB_GETCURSEL,0,0);
        const bool valid = n >= 0 && std::size_t(n) < (choosing_map ? sources().size() : files.size());
        if (valid) (choosing_map ? selected() : recording) = n;
        const bool external = valid && !choosing_map && !files[n].argument.empty();
        SetDlgItemTextA(handle,play,external ? prompt() : "Play replay");
        EnableWindow(GetDlgItem(handle,play),valid);
        const char* message = "Space to pause   /   Esc to exit playback";
        if ((external || choosing_map) && generated() && !generated_map)
            message = "Use the original random map or browse for it";
        else if (external && sources().empty())
            message = needs_campaign() ? "Original campaign required" : "Original map required";
        else if (external || choosing_map)
            message = needs_campaign() ? "Select the original campaign" : "Select the original map";
        SetDlgItemTextA(handle,hint,message);
    }

    bool populate()
    {
        if (choosing_map && generated() && personal.empty()) {
            personal.push_back({"",i18n::translate("Automatic / My random map")});
            personal.insert(personal.end(),maps.begin(),maps.end());
        }
        SetDlgItemTextA(handle,1684,choosing_map ? prompt() : "Replays");
        auto box = GetDlgItem(handle,list);
        const bool empty = choosing_map ? sources().empty() : files.empty();
        SetDlgItemTextA(handle,title,choosing_map ? "Browse for the original file" : "No replays yet");
        ShowWindow(GetDlgItem(handle,title),empty ? SW_SHOW : SW_HIDE);
        ShowWindow(box,empty ? SW_HIDE : SW_SHOW);
        SendMessageA(box,LB_RESETCONTENT,0,0);
        SendMessageA(box,LB_SETITEMHEIGHT,0,24);
        auto add = [&](const std::string& text) { return SendMessageA(box,LB_ADDSTRING,0,LPARAM(text.c_str())) >= 0; };
        if (choosing_map) {
            for (const auto& item : sources()) if (!add(item.label)) return false;
        } else {
            for (const auto& item : files) {
                auto name = fs::path(item.path).stem().string();
                for (char& c : name) if (static_cast<unsigned char>(c) < 32) c = ' ';
                if (!add(name + "     " + i18n::translate(item.mode))) return false;
            }
        }
        SendMessageA(box,LB_SETCURSEL,choosing_map ? selected() : recording,0);
        update();
        SetFocus(empty ? GetDlgItem(handle,browse) : box);
        return true;
    }

    static INT_PTR CALLBACK process(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* d = reinterpret_cast<Dialog*>(GetWindowLongPtrA(hwnd,GWLP_USERDATA));
        if (d && msg == WM_COMMAND) {
            const int id = LOWORD(w);
            if (id == list && HIWORD(w) == LBN_SELCHANGE) d->update();
            else if (id == browse && HIWORD(w) == BN_CLICKED) {
                d->browsing = true;
                d->result = SetupResult::start;
            } else if (id == back || id == IDCANCEL) {
                if (!d->choosing_map) d->result = SetupResult::back;
                else {
                    d->choosing_map = false;
                    if (!d->populate()) d->result = SetupResult::error;
                }
            } else if (id == play || id == IDOK || (id == list && HIWORD(w) == LBN_DBLCLK)) {
                d->update();
                if (!IsWindowEnabled(GetDlgItem(hwnd,play))) return TRUE;
                if (!d->choosing_map && !d->files[d->recording].argument.empty()) {
                    d->choosing_map = true;
                    if (!d->populate()) d->result = SetupResult::error;
                } else d->result = SetupResult::start;
            } else return OwnerDraw::Default_Dialog_Proc(hwnd,msg,w,l);
            return TRUE;
        }
        return OwnerDraw::Default_Dialog_Proc(hwnd,msg,w,l);
    }

    bool open(const std::string& field)
    {
        if (!screen.draw([](Canvas c) {
            c.box(0,0,800,600,dark);
            c.box(624,0,176,600,rgb(0x121f2b));
            c.box(624,0,1,600,border);
            c.box(639,138,156,3,cyan);
            c.box(34,40,48,4,cyan);
            c.label(34,62,"Replays",paper,4);
            c.box(34,522,552,1,border);
        })) return false;
        handle = OwnerDraw::Begin_Dialog(297,process,0);
        if (!handle) return false;
        SetWindowLongPtrA(handle,GWLP_USERDATA,LONG_PTR(this));
        for (int i = 0; i < int(maps.size()); ++i) if (maps[i].path == field) map = i;
        SetDlgItemTextA(handle,title,"No replays yet");
        SetDlgItemTextA(handle,back,"Back");
        MoveWindow(GetDlgItem(handle,1684),638,1,156,21,FALSE);
        MoveWindow(GetDlgItem(handle,play),638,198,156,37,FALSE);
        if (!CreateWindowExA(0,"Button","Browse files",WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             638,245,156,37,handle,HMENU(browse),GetModuleHandleA(nullptr),nullptr))
            return false;
        MoveWindow(GetDlgItem(handle,back),638,555,156,37,FALSE);
        MoveWindow(GetDlgItem(handle,title),34,270,552,40,FALSE);
        MoveWindow(GetDlgItem(handle,list),34,116,552,386,FALSE);
        MoveWindow(GetDlgItem(handle,hint),34,542,552,28,FALSE);
        if (!populate()) return false;
        OwnerDraw::Display_Dialog(handle);
        return window::repaint();
    }

    SetupResult run()
    {
        while (MainWindow && IsWindowVisible(handle) && result == SetupResult::pending) {
            Windows_Message_Handler();
            if (auto* audio = audio::Library::current()) audio->poll();
            if (result == SetupResult::pending) SDL_Delay(8);
        }
        if (!MainWindow) return SetupResult::leave;
        return result == SetupResult::pending ? SetupResult::back : result;
    }
};
} // namespace

Entries replays()
{
    Replays files;
    if (!collect(directory(), files)) return {};
    Entries entries;
    for (const auto& file : files) {
        auto name = fs::path(file.path).filename().string();
        for (char& c : name) if (static_cast<unsigned char>(c) < 32) c = ' ';
        entries.push_back({name, file.mode});
    }
    return entries;
}

bool recording_available()
{
    const char* flag = std::getenv("RA2_CONFIG_READONLY");
    return (!flag || std::string_view(flag) != "1") && !directory().empty();
}

bool add_recording(Args& args, bool record)
{
    if (!record) return true;
    if (!recording_available()) return false;
    std::string suffix;
    for (auto it = args.begin(); it != args.end(); ++it) {
        if (*it == "--resume" || *it == "--record-file" || *it == "--replay-file") return false;
        // Local players can start at the same second and share a data folder.
        if (*it == "--host") suffix = "-P1";
        if (*it == "--join") suffix = "-P2";
        if (*it == "--seat") {
            if (++it == args.end() || it->size() != 1 || (*it)[0] < '1' || (*it)[0] > '8') return false;
            suffix = "-P" + *it;
        }
    }
    auto folder = directory();
    std::error_code error;
    fs::create_directories(folder,error);
    if (error || ::access(folder.c_str(),W_OK | X_OK)) return false;
    std::time_t now = std::time(nullptr);
    std::tm local{};
    char stamp[32];
    if (!localtime_r(&now,&local) || !std::strftime(stamp,sizeof(stamp),"%Y-%m-%d_%H-%M-%S",&local)) return false;
    for (int i = 0; i < 1000; ++i) {
        auto path = folder / (stamp + suffix + (i ? "-" + std::to_string(i) : std::string{}) + ".rec");
        if (fs::symlink_status(path,error).type() == fs::file_type::not_found) {
            args.insert(args.end(),{"--record-file",path.string()});
            return true;
        }
        if (error) return false;
    }
    return false;
}

SetupResult replay_dialog(Args& args, const Entries& maps, const std::string& field)
{
    Replays files;
    // The player can open a recording elsewhere even without a local library.
    if (!collect(directory(),files)) files.clear();
    const Entries campaigns = custom_campaigns();
    // Close the original dialog before entering the browser. Each owns
    // its own DirectDraw screen and controls.
    int recording = 0;
    bool choosing = false;
    std::string source;
    for (;;) {
        bool browsing;
        {
            Dialog dialog{files,maps,campaigns};
            dialog.recording = recording;
            dialog.choosing_map = choosing;
            if (!dialog.open(field)) return SetupResult::error;
            auto result = dialog.run();
            if (result != SetupResult::start) return result;
            recording = dialog.recording;
            choosing = dialog.choosing_map;
            browsing = dialog.browsing;
            if (choosing && !browsing) source = dialog.sources().at(dialog.selected()).path;
        }
        if (!browsing) break;
        FileKind kind = FileKind::replay;
        if (choosing) {
            auto option = files.at(recording).argument;
            kind = option == "--campaign" ? FileKind::campaign :
                   option == "--scenario" ? FileKind::scenario : FileKind::field;
        }
        std::string path = choosing ? files.at(recording).path : "";
        auto result = pick_file(kind, path);
        if (result == SetupResult::back) continue;
        if (result != SetupResult::start) return result;
        if (choosing) {
            source = path;
            break;
        }
        Replay picked;
        if (!describe(path,picked)) return SetupResult::error;
        auto same = std::find_if(files.begin(), files.end(), [&](const Replay& it) { return it.path == path; });
        if (same == files.end()) {
            recording = int(files.size());
            files.push_back(std::move(picked));
        } else {
            recording = int(same - files.begin());
            *same = std::move(picked);
        }
        if (files[recording].argument.empty()) break;
        choosing = true;
    }
    const auto& item = files.at(recording);
    Replay check;
    if (!describe(item.path,check) || check.date != item.date || check.argument != item.argument ||
        check.generated != item.generated ||
        (!item.generated && check.argument.empty() != source.empty()) ||
        std::string_view(check.mode) != item.mode)
        return SetupResult::error;
    args = {"--replay-file",item.path};
    if (!item.argument.empty() && !source.empty()) {
        args.emplace_back(item.argument);
        args.push_back(file_argument(source));
    }
    return SetupResult::start;
}

bool exercise_replay_dialog()
{
    // The menu self-test must never enumerate or write the user's data.
    const Entries maps{{"demo.map","Demo"},{"test.map","Test"}};
    Replays files;
    const Entries campaigns{{"test.campaign","Campaign"}};
    Dialog dialog{files,maps,campaigns};
    if (!dialog.open({}) || IsWindowEnabled(GetDlgItem(dialog.handle,play))) return false;
    files = {{"solo.rec","Solo trial",{}}, {"field.rec","Base vs. AI","--battlefield"},
             {"custom.rec","Custom campaign","--campaign"},
             {"generated.rec","Skirmish","--battlefield",{},true}};
    if (!dialog.populate()) return false;
    auto click = [&](int id, int row = -1) {
        HWND item = GetDlgItem(dialog.handle,id);
        RECT rect{};
        if (row >= 0 ? SendMessageA(item,LB_GETITEMRECT,row,LPARAM(&rect)) != 0 : !GetClientRect(item,&rect)) return false;
        POINT p{(rect.left+rect.right)/2,(rect.top+rect.bottom)/2};
        if (!ClientToScreen(item,&p) || !ScreenToClient(MainWindow,&p) || !events::push_click(p)) return false;
        Windows_Message_Handler();
        return true;
    };
    return click(list,1) && dialog.recording == 1 && click(play) && dialog.choosing_map &&
           click(list,1) && dialog.map == 1 && click(back) && !dialog.choosing_map &&
           click(list,2) && click(play) && dialog.choosing_map && dialog.needs_campaign() &&
           dialog.selected() == 0 && dialog.sources().size() == 1 && click(back) &&
           click(list,3) && click(play) && dialog.choosing_map && dialog.generated() &&
           dialog.selected() == 0 && dialog.sources().size() == maps.size()+1 &&
           dialog.sources().front().path.empty() && click(list,2) && dialog.selected() == 2 &&
           dialog.sources()[2].path == maps[1].path && click(back) &&
           click(list,1) && click(play) && !dialog.generated() && dialog.map == 1 && click(play) &&
           dialog.result == SetupResult::start && !dialog.needs_campaign();
}
} // namespace ra2::game
