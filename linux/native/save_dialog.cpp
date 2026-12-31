// SPDX-License-Identifier: GPL-3.0-or-later
#include "save_dialog.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include "always.h"
#include "input_events.h"
#include "msgloop.h"
#include "screen.h"
#include "session.h"
#include "windlg.h"
#include "../audio/library.h"
#include "../font/localization.h"
#include "../storage/check_save.h"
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
using storage::SaveCompatibility;
constexpr int verify = 1861, back = 1670, first = 17310, status = 17320;
constexpr std::array labels{"FILE", "DESCRIPTION", "SAVED AT", "PLAYER HOUSE", "GAME TYPE",
                            "CAMPAIGN / SCENARIO", "FILE VERSION", "SAVE FORMAT", "CONTENTS"};

std::string type(int game)
{
    switch (game) {
    case GAME_NORMAL: return "Single player";
    case GAME_SKIRMISH: return "Skirmish";
    case GAME_IPX: return "LAN game";
    case GAME_MODEM: return "Modem";
    case GAME_SERIAL_MODEM:
    case GAME_NULL_MODEM: return "Serial connection";
    case GAME_INTERNET: return "Internet game";
    default: return std::to_string(game);
    }
}

struct Details {
    Screen screen{800,600};
    HWND handle = nullptr;
    std::string path;
    storage::SaveDetails info;
    SetupResult result = SetupResult::pending;
    ~Details() { if (handle) OwnerDraw::End_Dialog(handle); }

    void update(bool full)
    {
        info = storage::inspect_save(path.c_str(),full);
        const bool valid = info.error.empty();
        std::array<std::string,labels.size()> values;
        values[0] = std::filesystem::path(path).filename().string();
        if (valid || info.compatibility != SaveCompatibility::unknown || !info.description.empty()) {
            values[1] = info.description;
            values[2] = info.saved_at;
            values[3] = info.house;
            values[4] = i18n::translate(type(info.game_type).c_str());
            values[5] = (info.campaign < 0 ? "-" : std::to_string(info.campaign)) +
                        " / " + std::to_string(info.scenario);
            char version[48];
            std::snprintf(version, sizeof(version), "%d   /   0x%08X", info.version, info.internal_version);
            values[6] = version;
            values[7] = i18n::translate(info.compatibility == SaveCompatibility::linux_build ? "Current Linux build" :
                                       info.compatibility == SaveCompatibility::windows ? "Windows 1.001" : "Other version");
        }
        if (info.verified) {
            values[8] = std::to_string(info.blocks) + " " + i18n::translate("blocks") + "   /   " +
                        std::to_string(info.bytes) + " " + i18n::translate("unpacked bytes");
        } else if (valid) values[8] = i18n::translate("Not checked");
        for (std::size_t i = 0; i < values.size(); ++i) {
            std::string text;
            for (char ch : values[i]) {
                if (ch == '&') text += '&';
                text += ch;
            }
            SetDlgItemTextA(handle,first+i,text.empty() ? "-" : text.c_str());
        }
        SetDlgItemTextA(handle,status,valid ? info.verified ? "Compressed data checked" :
                            "Check the compressed data separately" : i18n::translate(info.error.c_str()));
        EnableWindow(GetDlgItem(handle,verify),valid && !info.verified);
        SetFocus(GetDlgItem(handle,valid && !info.verified ? verify : back));
    }

    static INT_PTR CALLBACK process(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* self = reinterpret_cast<Details*>(GetWindowLongPtrA(hwnd,GWLP_USERDATA));
        if (msg == WM_COMMAND && self) {
            const int id = LOWORD(w);
            if (id == back || id == IDCANCEL) self->result = SetupResult::back;
            else if ((id == verify || id == IDOK) && IsWindowEnabled(GetDlgItem(hwnd,verify))) self->update(true);
            else return OwnerDraw::Default_Dialog_Proc(hwnd,msg,w,l);
            return TRUE;
        }
        return OwnerDraw::Default_Dialog_Proc(hwnd,msg,w,l);
    }

    bool open(const std::string& file)
    {
        path = file;
        if (!screen.draw([](Canvas c) {
            c.box(0,0,800,600,dark);
            c.box(624,0,176,600,rgb(0x121f2b));
            c.box(624,0,1,600,border);
            c.box(639,138,156,3,cyan);
            c.box(34,29,48,4,cyan);
            c.label(34,48,"SAVE DETAILS",paper,3);
            for (std::size_t i = 0; i < labels.size(); ++i) {
                const int y = 99 + i * 43;
                c.box(34,y,554,1,border);
                c.label(36,y + 18,labels[i],muted,1);
            }
            c.box(34,486,554,1,border);
            c.label(36,562,"READ ONLY / NO GAME OBJECTS LOADED",cyan,1);
        })) return false;
        handle = OwnerDraw::Begin_Dialog(297,process,0);
        if (!handle) return false;
        SetWindowLongPtrA(handle,GWLP_USERDATA,LONG_PTR(this));
        for (auto item = GetWindow(handle,GW_CHILD); item; item = GetWindow(item,GW_HWNDNEXT))
            ShowWindow(item,SW_HIDE);
        auto button = [&](int id, int y, const char* text) {
            auto control = GetDlgItem(handle,id);
            if (!control || !MoveWindow(control,638,y,156,37,FALSE)) return false;
            SetWindowTextA(control,text);
            ShowWindow(control,SW_SHOW);
            return true;
        };
        if (!button(verify,166,"Check save") || !button(back,555,"Back")) return false;
        auto label = [&](int id, int x, int y, int width) {
            return CreateWindowExA(0,"Static","",WS_CHILD|WS_VISIBLE|SS_CENTERIMAGE,
                                   x,y,width,30,handle,HMENU(id),GetModuleHandleA(nullptr),nullptr);
        };
        for (std::size_t i = 0; i < labels.size(); ++i)
            if (!label(first+i,197,105+i*43,391)) return false;
        if (!label(status,36,506,552)) return false;
        update(false);
        OwnerDraw::Display_Dialog(handle);
        return window::repaint();
    }
};
} // namespace

SetupResult save_dialog(const std::string& path)
{
    Details dialog;
    if (!dialog.open(path)) return SetupResult::error;
    while (MainWindow && IsWindowVisible(dialog.handle) && dialog.result == SetupResult::pending) {
        Windows_Message_Handler();
        if (auto* library = audio::Library::current()) library->poll();
        if (dialog.result == SetupResult::pending) SDL_Delay(8);
    }
    return MainWindow ? SetupResult::back : SetupResult::leave;
}

bool exercise_save_dialog()
{
    const char* path = std::getenv("RA2_TEST_SAV_FILE");
    if (!path || !*path) return true;
    for (const std::string file : {path,"Win.sav","Broken.sav","bad.sav"}) {
        Details dialog;
        if (!dialog.open(file) || dialog.info.verified || dialog.info.blocks || dialog.info.bytes) return false;
        const bool bad = file == "bad.sav";
        if (IsWindowEnabled(GetDlgItem(dialog.handle,verify)) == bad) return false;
        if (!bad) {
            if (dialog.info.house != "Test house" || dialog.info.description != "地图存档") return false;
            if (file == "Win.sav" && dialog.info.compatibility != SaveCompatibility::windows) return false;
            SendDlgItemMessageA(dialog.handle,verify,BM_CLICK,0,0);
            if (dialog.info.verified != (file != "Broken.sav") ||
                IsWindowEnabled(GetDlgItem(dialog.handle,verify)) || !window::repaint()) return false;
        }
        if (!events::push_key(SDL_SCANCODE_ESCAPE)) return false;
        Windows_Message_Handler();
        if (dialog.result != SetupResult::back && IsWindowVisible(dialog.handle)) return false;
    }
    std::puts("ra2: read-only save preview and verification OK");
    return true;
}
} // namespace ra2::game
