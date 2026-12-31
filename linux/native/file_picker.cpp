// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <strings.h>
#include "always.h"
#include "file_picker.h"
#include "launch_folder.h"
#include "settings.h"
#include "steam_folders.h"
#include "image_view.h"
#include "file_path.h"
#include "game_archive.h"
#include "map_generator.h"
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
constexpr int list = 1860, open_id = 1861, back = 1670, hint = 1685;
constexpr int location = 17251, parent = 17252, home = 17253, game = 17254, local = 17255;
constexpr int use_folder = 17256, find_steam = 17274;

bool zip_file(const fs::path& path)
{
    return !strcasecmp(path.extension().c_str(), ".zip");
}

bool map_pack(const fs::path& path)
{
    const auto ext = path.extension();
    return !strcasecmp(ext.c_str(), ".mmx") || !strcasecmp(ext.c_str(), ".yro");
}

bool package(const fs::path& path)
{
    return map_pack(path) || zip_file(path) || !strcasecmp(path.extension().c_str(), ".mix");
}

bool map_file(const fs::path& path)
{
    const auto ext = path.extension();
    return !strcasecmp(ext.c_str(), ".map") || !strcasecmp(ext.c_str(), ".mpr") ||
           !strcasecmp(ext.c_str(), ".yrm");
}

bool accepts(FileKind kind, const fs::path& path)
{
    auto ext = path.extension().string();
    auto is = [&](const char* suffix) { return !strcasecmp(ext.c_str(), suffix); };
    switch (kind) {
    case FileKind::field: return map_file(path) || package(path);
    case FileKind::scenario: return is(".map");
    case FileKind::campaign: return is(".campaign");
    case FileKind::replay: return is(".rec");
    case FileKind::save: return is(".sav");
    case FileKind::movie: return is(".bik") || is(".vqa");
    case FileKind::model: return is(".vxl");
    case FileKind::image: return is(".shp") || is(".pcx") || is_theater_image(path.c_str());
    case FileKind::art_profile: return is(".ini");
    default: return false;
    }
}

const char* prompt(FileKind kind)
{
    switch (kind) {
    case FileKind::field: return "Choose map";
    case FileKind::scenario: return "Choose mission";
    case FileKind::campaign: return "Choose campaign";
    case FileKind::replay: return "Choose replay";
    case FileKind::save: return "Choose .sav file";
    case FileKind::movie: return "Choose movie";
    case FileKind::model: return "Choose voxel model";
    case FileKind::image: return "Choose SHP or PCX image";
    case FileKind::art_profile: return "Choose an art profile (.ini)";
    case FileKind::folder: return "Choose game folder";
    default: return "Browse files";
    }
}

struct Picker {
    FileKind kind;
    Screen screen{800,600};
    HWND handle = nullptr;
    SetupResult result = SetupResult::pending;
    struct Item { fs::path path; bool folder; };
    fs::path folder, chosen, container;
    std::vector<Item> items;
    std::size_t next_steam = 0;
    bool installation = false;

    explicit Picker(FileKind type) : kind(type) {}
    ~Picker() { if (handle) OwnerDraw::End_Dialog(handle); }

    void message(const char* value) { SetDlgItemTextA(handle, hint, value); }

    bool visit(const fs::path& dir)
    {
        std::error_code ec;
        const auto path = fs::canonical(dir, ec);
        if (ec) return false;
        std::vector<Item> next;
        for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& entry = it->path();
            const auto name = entry.filename().string();
            if (name.empty() || name.front() == '.' || name.find_first_of("\r\n\t") != name.npos) continue;
            std::error_code error;
            const auto status = it->status(error);
            if (fs::is_directory(status)) next.push_back({entry, true});
            else if (fs::is_regular_file(status) && accepts(kind, entry)) next.push_back({entry, false});
        }
        if (ec) return false;
        std::sort(next.begin(), next.end(), [](const Item& a, const Item& b) {
            if (a.folder != b.folder) return a.folder;
            return a.path < b.path;
        });
        container.clear();
        folder = path;
        items = std::move(next);
        auto box = GetDlgItem(handle, list);
        SendMessageA(box, LB_RESETCONTENT, 0, 0);
        for (const auto& item : items) {
            auto text = (item.folder ? "[+]  " : "       ") + item.path.filename().string();
            if (SendMessageA(box, LB_ADDSTRING, 0, LPARAM(text.c_str())) < 0) return false;
        }
        EnableWindow(GetDlgItem(handle, parent), folder != folder.parent_path());
        SetDlgItemTextA(handle, location, (folder / "").c_str());
        message(kind == FileKind::folder ? "Select or paste a folder, then choose Use folder" :
                items.empty() ? "No matching files here" : "Open a folder or paste a file path above");
        SetFocus(box);
        return true;
    }

    void select()
    {
        int i = SendDlgItemMessageA(handle, list, LB_GETCURSEL, 0, 0);
        if (i >= 0 && std::size_t(i) < items.size())
            SetDlgItemTextA(handle, location, items[i].path.c_str());
    }

    void open_package(const fs::path& path, bool auto_select = true)
    {
        auto names = map_members(path.string());
        if (zip_file(path) && names.empty()) {
            message("No matching files here");
            return;
        }
        if (auto_select && names.size() == 1) {
            if (zip_file(path) && map_pack(names.front())) {
                open_package(path.string() + ':' + names.front());
                return;
            }
            chosen = path.string() + ':' + names.front();
            result = SetupResult::start;
            return;
        }
        auto box = GetDlgItem(handle, list);
        SendMessageA(box, LB_RESETCONTENT, 0, 0);
        items.clear();
        for (const auto& name : names) {
            if (SendMessageA(box, LB_ADDSTRING, 0, LPARAM(name.c_str())) < 0) break;
            items.push_back({path.string() + ':' + name, false});
        }
        container = path;
        folder = path.parent_path();
        EnableWindow(GetDlgItem(handle, parent), TRUE);
        SetDlgItemTextA(handle, location, (path.string() + ":").c_str());
        message(items.empty() ? "Enter the map name after the colon, e.g. NAME.MAP" : "Choose a map inside the package");
        SetFocus(items.empty() ? GetDlgItem(handle, location) : box);
    }

    void enter(bool confirm_folder = false)
    {
        char text[4096]{};
        if (!GetDlgItemTextA(handle, location, text, sizeof(text))) {
            message("Enter a file or folder");
            return;
        }
        std::string file = text, member;
        auto separator = kind == FileKind::folder ? file.npos : file.find(':');
        if (separator != std::string::npos) {
            member = file.substr(separator + 1);
            file.resize(separator);
        }
        std::error_code error;
        const auto path = fs::canonical(files::selected_spelling((folder / file).string()), error);
        if (error) {
            message("File or folder not found");
        } else if (separator == std::string::npos && fs::is_directory(path, error)) {
            if (!visit(path)) message("Cannot open this folder");
            else if (confirm_folder && kind == FileKind::folder) {
                if (installation) {
                    const auto found = try_installation(folder);
                    if (found == InstallResult::error) {
                        result = SetupResult::error;
                        return;
                    }
                    if (found == InstallResult::missing) {
                        message("Choose a complete Steam 1.001 installation.");
                        return;
                    }
                }
                chosen = folder;
                result = SetupResult::start;
            }
        } else if (!fs::is_regular_file(path, error) || !accepts(kind, path) ||
                   path.string().find_first_of(":\r\n\t\\") != std::string::npos ||
                   (separator != std::string::npos && !package(path))) {
            message("Choose a file of the indicated type");
        } else {
            auto source = path;
            // Only a ZIP can contain another map package. Keep the two
            // member names separate, including when the path was pasted.
            if (zip_file(path) && !member.empty()) {
                auto next = member.find(':');
                auto leaf = member.substr(0, next);
                if (leaf.find_first_of("/\r\n\t\\") != std::string::npos ||
                    (!map_pack(leaf) && (next != std::string::npos || !map_file(leaf)))) {
                    message("Choose a file of the indicated type");
                    return;
                }
                source = path.string() + ':' + leaf;
                member = next == std::string::npos ? "" : member.substr(next + 1);
            }
            if (package(source) && member.empty()) {
                open_package(source);
                return;
            }
            if (!member.empty() && (!map_file(member) || member.find_first_of(":/\r\n\t\\") != member.npos)) {
                message("Choose a file of the indicated type");
                return;
            }
            chosen = member.empty() ? source : fs::path(source.string() + ':' + member);
            result = SetupResult::start;
        }
    }

    static INT_PTR CALLBACK process(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* p = reinterpret_cast<Picker*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        if (msg != WM_COMMAND || !p) return OwnerDraw::Default_Dialog_Proc(hwnd, msg, w, l);
        int id = LOWORD(w);
        if (id == list && HIWORD(w) == LBN_SELCHANGE) p->select();
        else if (id == list && HIWORD(w) == LBN_DBLCLK) { p->select(); p->enter(); }
        else if (id == open_id || id == IDOK) p->enter();
        else if (id == use_folder) p->enter(true);
        else if (id == find_steam && p->kind == FileKind::folder) {
            const auto dirs = steam_folders();
            if (dirs.empty()) p->message("No Steam installation found. Paste a folder above.");
            else if (!p->visit(dirs[p->next_steam++ % dirs.size()])) p->message("Cannot open this folder");
            else if (dirs.size() > 1) p->message("Use this folder or search again for the next copy.");
        }
        else if (id == back || id == IDCANCEL) p->result = SetupResult::back;
        else if (id == home || id == game || id == parent || id == local) {
            fs::path dir;
            if (id == home) {
                if (const char* path = std::getenv("HOME")) dir = path;
            } else if (id == parent) {
                const auto path = p->container.string();
                const auto separator = path.find(':');
                if (separator != path.npos) {
                    p->open_package(path.substr(0, separator), false);
                    return TRUE;
                }
                dir = path.empty() ? p->folder.parent_path() : p->folder;
            }
            else if (id == game) dir = ".";
            else {
                dir = generated_map_directory();
                if (!dir.empty() && p->kind == FileKind::replay) dir = dir.parent_path() / "replays";
            }
            if (dir.empty() || !p->visit(dir)) p->message("Cannot open this folder");
        } else return OwnerDraw::Default_Dialog_Proc(hwnd, msg, w, l);
        return TRUE;
    }

    bool open(const fs::path& dir)
    {
        if (!screen.draw([&](Canvas c) {
            c.box(0,0,800,600,dark);
            c.box(624,0,176,600,rgb(0x121f2b));
            c.box(624,0,1,600,border);
            c.box(639,138,156,3,cyan);
            c.box(34,24,48,4,cyan);
            c.label(34,41,installation ? "Choose Steam 1.001 game folder" : prompt(kind),paper,3);
            c.box(34,522,552,1,border);
        })) return false;
        handle = OwnerDraw::Begin_Dialog(297, process, 0);
        if (!handle) return false;
        SetWindowLongPtrA(handle, GWLP_USERDATA, LONG_PTR(this));
        ShowWindow(GetDlgItem(handle,1036), SW_HIDE);
        SetDlgItemTextA(handle,1684,kind == FileKind::folder ? "Game folder" : "Browse files");
        SetDlgItemTextA(handle,open_id,"Open");
        SetDlgItemTextA(handle,back,"Back");
        MoveWindow(GetDlgItem(handle,1684),638,1,156,21,FALSE);
        MoveWindow(GetDlgItem(handle,open_id),638,166,156,37,FALSE);
        MoveWindow(GetDlgItem(handle,back),638,555,156,37,FALSE);
        MoveWindow(GetDlgItem(handle,list),34,128,552,378,FALSE);
        MoveWindow(GetDlgItem(handle,hint),34,542,552,28,FALSE);
        SendDlgItemMessageA(handle,list,LB_SETITEMHEIGHT,0,24);
        auto add = [&](int id, int y, const char* label) {
            return CreateWindowExA(0,"Button",label,WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
                                   638,y,156,37,handle,HMENU(id),GetModuleHandleA(nullptr),nullptr);
        };
        if (!add(parent,212,"Up one folder") || !add(home,258,"Home folder") ||
            !add(game,304,"Game folder") ||
            (kind == FileKind::folder ? (!add(use_folder,350,"Use folder") || !add(find_steam,396,"Find Steam game")) :
             kind != FileKind::save && kind != FileKind::movie && kind != FileKind::model && kind != FileKind::image &&
             kind != FileKind::art_profile && !add(local,350,kind == FileKind::replay ? "My replays" : "My maps")))
            return false;
        auto edit = CreateWindowExA(0,"Edit","",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_BORDER|ES_AUTOHSCROLL,
                                    34,82,552,30,handle,HMENU(location),GetModuleHandleA(nullptr),nullptr);
        if (!edit) return false;
        SendMessageA(edit, EM_SETLIMITTEXT, 4095, 0);
        if (!visit(dir) && !visit(".")) return false;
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

SetupResult pick_file(FileKind kind, std::string& path)
{
    Picker picker(kind);
    const auto start = kind == FileKind::folder ? fs::path(path) : fs::path(path).parent_path();
    if (!picker.open(start.empty() ? "." : start)) return SetupResult::error;
    const auto result = picker.run();
    if (result == SetupResult::start) path = picker.chosen.string();
    return result;
}

SetupResult pick_installation()
{
    Picker picker(FileKind::folder);
    picker.installation = true;
    if (!picker.open(".")) return SetupResult::error;
    const auto result = picker.run();
    if (result != SetupResult::start) return result;
    const auto saved = change_menu_directory(picker.chosen.string());
    if (saved == FolderResult::unavailable) return SetupResult::error;
    if (saved == FolderResult::temporary)
        std::fputs("ra2: game folder selected for this session only\n", stderr);
    return SetupResult::start;
}

const char* source_option(FileKind kind)
{
    switch (kind) {
    case FileKind::field: return "--battlefield";
    case FileKind::scenario: return "--scenario";
    case FileKind::campaign: return "--campaign";
    case FileKind::replay: return "--replay-file";
    default: return nullptr;
    }
}

std::string file_argument(const std::string& name)
{
    // A local file can start with '-' and must not be parsed as an option.
    return !name.empty() && name[0] == '-' ? "./" + name : name;
}

bool exercise_file_picker()
{
    char folder[] = "/tmp/ra2-files-XXXXXX";
    if (!mkdtemp(folder)) return false;
    struct Scratch {
        fs::path dir;
        ~Scratch() { std::error_code error; fs::remove_all(dir, error); }
    } root{folder};
    const auto child = root.dir / "地图 文件";
    const auto field = child / "水面 1.YRM";
    const auto mission = child / "Test.MAP";
    const auto campaign = child / "渡口.CAMPAIGN";
    const auto replay = child / "Demo.REC";
    const auto save = child / "存档 One.SaV";
    const auto video = child / "短片.BiK";
    const auto intro = child / "开场.vQa";
    const auto model = child / "机翼.VxL";
    const auto art = child / "演练 美术.InI";
    const auto shape = child / "图标 1.ShP", picture = child / "图标 2.pCx";
    std::error_code error;
    if (!fs::create_directory(child, error)) return false;
    for (const auto& name : {field, mission, campaign, replay, save, video, intro, model, shape, picture,
                              root.dir / "hidden.ini"})
        if (!std::ofstream(name)) return false;
    if (!(std::ofstream(art) << "[BuildingImages]\r\nHub=Station\r\n")) return false;
    const auto previous = fs::current_path(error);
    if (error) return false;
    auto click = [](Picker& picker, int id, int row = -1) {
        auto item = GetDlgItem(picker.handle,id);
        RECT rect{};
        if (row >= 0 ? SendMessageA(item, LB_GETITEMRECT, row, LPARAM(&rect)) != 0 :
                       !GetClientRect(item,&rect)) return false;
        POINT pt{(rect.left + rect.right)/2,(rect.top + rect.bottom)/2};
        if (!ClientToScreen(item,&pt) || !ScreenToClient(MainWindow,&pt) || !events::push_click(pt)) return false;
        Windows_Message_Handler();
        return true;
    };
    {
        Picker picker(FileKind::field);
        if (!picker.open(root.dir) || picker.items.size() != 1) return false;
        if (!click(picker,list,0) || !click(picker,open_id) || picker.folder != child || picker.items.size() != 2 ||
            !click(picker,parent) || picker.folder != root.dir) return false;
        SetDlgItemTextA(picker.handle,location,replay.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::pending) return false;
        SetDlgItemTextA(picker.handle,location,field.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::start || picker.chosen != field) return false;
    }
    {
        // A partial install must not replace the active folder. The regular
        // tools picker below can still select an arbitrary data directory.
        Picker picker(FileKind::folder);
        picker.installation = true;
        if (!picker.open(root.dir) || !click(picker, list, 0) || !click(picker, use_folder) ||
            picker.result != SetupResult::pending || !picker.chosen.empty() || picker.folder != child ||
            fs::current_path(error) != previous || error || !click(picker, back) ||
            picker.result != SetupResult::back) return false;
    }
    {
        Picker picker(FileKind::folder);
        if (!picker.open(root.dir) || !GetDlgItem(picker.handle,find_steam) || picker.items.size() != 1 ||
            !click(picker, list, 0) || !click(picker, open_id) ||
            picker.folder != child || !picker.items.empty() || picker.result != SetupResult::pending)
            return false;
        SetDlgItemTextA(picker.handle, location, save.c_str());
        if (!click(picker, use_folder) || picker.result != SetupResult::pending ||
            !click(picker, parent) || !click(picker, list, 0) || !click(picker, use_folder) ||
            picker.result != SetupResult::start || picker.chosen != child) return false;
    }
    {
        Picker picker(FileKind::art_profile);
        if (!picker.open(child) || picker.items.size() != 1 || picker.items[0].path != art ||
            GetDlgItem(picker.handle,local) || source_option(picker.kind)) return false;
        for (const auto& rejected : {field, fs::path(art.string() + ":Other.ini")}) {
            SetDlgItemTextA(picker.handle,location,rejected.c_str());
            if (!click(picker,open_id) || picker.result != SetupResult::pending || !picker.chosen.empty())
                return false;
        }
        if (!click(picker,list,0) || !click(picker,open_id) ||
            picker.result != SetupResult::start || picker.chosen != art) return false;
    }
    const auto maps = root.dir / "Карты";
    if (!fs::create_directory(maps, error)) return false;
    auto paste = [&](const fs::path& text, const fs::path& expected) {
        Picker picker(FileKind::field);
        if (!picker.open(root.dir)) return false;
        SetDlgItemTextA(picker.handle, location, text.c_str());
        if (!click(picker, open_id)) return false;
        return picker.chosen == expected &&
               picker.result == (expected.empty() ? SetupResult::pending : SetupResult::start);
    };
    const auto summer = maps / "Été.YRM", alternate = maps / "été.yrm";
    if (!std::ofstream(summer) || !paste("карты/ÉTÉ.yrm", summer)) return false;
    // A pasted spelling must either name one file exactly or have one unique match.
    if (!std::ofstream(alternate) || !paste("КАРТЫ/ÉTÉ.yrm", {}) ||
        !paste("КАРТЫ/été.yrm", alternate) || !paste(summer, summer)) return false;
    // catalog_test.py supplies the same synthetic package used by --check-map.
    if (const char* fixture = std::getenv("RA2_TEST_MAP_ZIP")) {
        const fs::path zip(fixture);
        const auto local_zip = maps / "Été.ZiP";
        const auto typed = root.dir / "карты" / "ÉTÉ.zip";
        const auto other_zip = maps / "été.zip";
        const auto member = [](const fs::path& path) { return path.string() + ":水面 2.MpR"; };
        if (!fs::copy_file(zip, local_zip, error) || !paste(member(typed), member(local_zip)) ||
            !fs::copy_file(zip, other_zip, error) || !paste(member(typed), {}) ||
            !paste(member(other_zip), member(other_zip))) return false;
        Picker picker(FileKind::field);
        const auto inner = zip.string() + ":Bonus.YRO";
        const auto second = inner + ":Next.MAP";
        auto open_item = [&](const fs::path& path) {
            for (std::size_t i = 0; i < picker.items.size(); ++i)
                if (picker.items[i].path == path) return click(picker,list,int(i)) && click(picker,open_id);
            return false;
        };
        if (!picker.open(zip.parent_path()) || !open_item(zip) || picker.items.size() != 2 ||
            !open_item(inner) || picker.items.size() != 2 ||
            !click(picker,parent) || picker.container != zip ||
            !click(picker,parent) || !picker.container.empty() || picker.folder != zip.parent_path()) return false;
        SetDlgItemTextA(picker.handle,location,(zip.string() + ":水面 2.MpR:Extra.map").c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::pending) return false;
        SetDlgItemTextA(picker.handle,location,inner.c_str());
        if (!click(picker,open_id) || !open_item(second) ||
            picker.result != SetupResult::start || picker.chosen != second) return false;
    }
    {
        Picker picker(FileKind::model);
        if (!picker.open(child) || picker.items.size() != 1 ||
            IsWindowVisible(GetDlgItem(picker.handle,local))) return false;
        SetDlgItemTextA(picker.handle,location,model.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::start || picker.chosen != model) return false;
    }
    {
        Picker picker(FileKind::movie);
        if (!picker.open(child) || picker.items.size() != 2 ||
            IsWindowVisible(GetDlgItem(picker.handle,local))) return false;
        SetDlgItemTextA(picker.handle,location,mission.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::pending) return false;
        SetDlgItemTextA(picker.handle,location,video.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::start || picker.chosen != video) return false;
    }
    {
        Picker picker(FileKind::image);
        if (!picker.open(child) || picker.items.size() != 2 || GetDlgItem(picker.handle,local) ||
            picker.items[0].path != shape || picker.items[1].path != picture ||
            !click(picker,list,0) || !click(picker,open_id) ||
            picker.result != SetupResult::start || picker.chosen != shape) return false;
    }
    {
        Picker picker(FileKind::image);
        if (!picker.open(child)) return false;
        SetDlgItemTextA(picker.handle,location,model.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::pending) return false;
        // Enter a full external path through SDL, without using the clipboard.
        auto edit = GetDlgItem(picker.handle,location);
        SetFocus(edit);
        SendMessageA(edit,EM_SETSEL,0,-1);
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.text = picture.c_str();
        if (!SDL_PushEvent(&text)) return false;
        Windows_Message_Handler();
        if (!click(picker,open_id) || picker.result != SetupResult::start || picker.chosen != picture) return false;
    }
    {
        const auto house = child / "温带 房屋.TeM", tile = child / "草地01.tem";
        // One 1x1 frame with a single pixel at offset 32.
        char shape[33]{};
        shape[2] = shape[4] = shape[6] = shape[12] = shape[14] = shape[32] = 1;
        shape[28] = 32;
        if (!std::ofstream(house,std::ios::binary).write(shape,sizeof(shape)) ||
            !std::ofstream(tile,std::ios::binary).write(shape,sizeof(shape)-1)) return false;
        Picker picker(FileKind::image);
        if (!picker.open(child) || picker.items.size() != 3) return false;
        SetDlgItemTextA(picker.handle,location,tile.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::pending) return false;
        SetDlgItemTextA(picker.handle,location,house.c_str());
        if (!click(picker,open_id) || picker.result != SetupResult::start || picker.chosen != house) return false;
    }
    {
        Picker picker(FileKind::image);
        if (!picker.open(child) || !events::push_key(SDL_SCANCODE_ESCAPE)) return false;
        Windows_Message_Handler();
        if (picker.result != SetupResult::back || !picker.chosen.empty()) return false;
    }
    for (auto kind : {FileKind::campaign, FileKind::replay, FileKind::scenario, FileKind::save}) {
        Picker picker(kind);
        if (!picker.open(child) || picker.items.size() != 1 ||
            picker.items[0].path != (kind == FileKind::campaign ? campaign :
                                    kind == FileKind::replay ? replay : kind == FileKind::save ? save : mission)) return false;
        SendMessageA(picker.handle, WM_COMMAND, IDCANCEL, 0);
        if (picker.result != SetupResult::back || !picker.chosen.empty()) return false;
    }
    return fs::current_path(error) == previous && !error && file_argument("-test.map") == "./-test.map";
}
} // namespace ra2::game
