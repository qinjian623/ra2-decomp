// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>
#include "trial_slots.h"
#include "always.h"
#include "globals.h"
#include "conquer.h"
#include "window.h"
#include "input_events.h"
#include "msgloop.h"
#include "windlg.h"
#include "../font/localization.h"

BOOL CALLBACK Game_Options_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void End_Dialog(HWND);
int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Display_Dialog(HWND);
}

namespace ra2::trial {
// Keep all paths and file operations inside the trial_store.py helper. Never
// pass player text to a shell, even when the name contains spaces or quotes.
int store_command(const char* operation, const char* name, std::string* output)
{
    const char* args[] = {std::getenv("RA2_TRIAL_PYTHON"), std::getenv("RA2_TRIAL_STORE"),
                          operation, std::getenv("RA2_TRIAL_KIND"), name, nullptr};
    if (!args[0] || !args[1] || !args[3]) return -1;
    SDL_Process* child = SDL_CreateProcess(args, output != nullptr);
    if (!child) return -1;
    int code = -1;
    if (output) {
        size_t size = 0;
        auto* data = static_cast<char*>(SDL_ReadProcess(child, &size, &code));
        if (data) output->assign(data, size);
        SDL_free(data);
    } else if (!SDL_WaitProcess(child, true, &code)) code = -1;
    SDL_DestroyProcess(child);
    return code;
}

namespace {
constexpr int back = 1670, title = 1684, hint = 1036, edit = 1318, save = 1735, load = 1039;

// Let the engine finish Pause_Scenario/Resume_Scenario before replacing
// the game state. All other buttons keep the original dialog procedure.
constexpr int menu_load = 1310, menu_save = 1311, menu_delete = 1312;
SlotMode selected = SlotMode::none;
bool save_allowed = false;
#ifdef RA2_TEST_SLOTS
int test_button;
#endif

bool read_only()
{
    const char* value = std::getenv("RA2_CONFIG_READONLY");
    return value && !std::strcmp(value, "1");
}

INT_PTR CALLBACK options_proc(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
        const int id = LOWORD(w);
        if (id == menu_save || id == menu_load || id == menu_delete) {
            if (!IsWindowEnabled(GetDlgItem(window, id))) return TRUE;
            selected = id == menu_save ? SlotMode::save : id == menu_load ? SlotMode::load : SlotMode::erase;
            return Game_Options_Dialog_Proc(window, WM_COMMAND, back, LPARAM(GetDlgItem(window, back)));
        }
    }
    const auto result = Game_Options_Dialog_Proc(window, message, w, l);
    if (message == WM_USER + 151) {
        // The engine looks for *.sav in the temporary mission directory.
        // The Linux stores are outside that directory and survive a restart.
        std::string names;
        const bool available = !store_command("list-all", nullptr, &names) && !names.empty();
        EnableWindow(GetDlgItem(window, menu_save), save_allowed && !read_only());
        EnableWindow(GetDlgItem(window, menu_load), available);
        EnableWindow(GetDlgItem(window, menu_delete), available && !read_only());
#ifdef RA2_TEST_SLOTS
        if (test_button) {
            std::printf("ra2: options save %d load %d\n", int(IsWindowEnabled(GetDlgItem(window, menu_save))),
                        int(IsWindowEnabled(GetDlgItem(window, menu_load))));
            const int id = IsWindowEnabled(GetDlgItem(window, test_button)) ? test_button : back;
            PostMessageA(window, WM_COMMAND, id, LPARAM(GetDlgItem(window, id)));
        }
#endif
    }
    return result;
}

struct Picker {
    bool writing, deleting;
    int list, accept;
    HWND dialog = nullptr;
    std::vector<std::string> names;
    SlotChoice choice;
    bool finished = false, confirming = false;

    explicit Picker(SlotMode mode) : writing(mode == SlotMode::save), deleting(mode == SlotMode::erase),
        list(writing ? 1319 : deleting ? 1320 : 1317), accept(writing ? save : deleting ? 1736 : load) {}
    ~Picker() { if (dialog) OwnerDraw::End_Dialog(dialog); }

    void label(int id, const char* key) { SetDlgItemTextA(dialog, id, i18n::translate(key)); }
    int row() const { return int(SendDlgItemMessageA(dialog, list, LB_GETCURSEL, 0, 0)); }

    void reset()
    {
        confirming = false;
        label(hint, writing ? "ENTER SAVE NAME" : "SELECT A SAVE");
        label(accept, writing ? "SAVE" : deleting ? "DELETE" : "LOAD");
    }

    void submit()
    {
        if (writing) {
            char text[128]{};
            GetDlgItemTextA(dialog, edit, text, sizeof(text));
            std::string name(text);
            if (name.empty() || name.front() == ' ' || name.back() == ' ' ||
                    name.find_first_of("/\\\r\n\t") != std::string::npos) {
                label(hint, "INVALID SAVE NAME");
                SetFocus(GetDlgItem(dialog, edit));
                return;
            }
            if (!confirming && std::find(names.begin(), names.end(), name) != names.end()) {
                confirming = true;
                label(hint, "OVERWRITE SAVE?");
                label(accept, "OVERWRITE");
                SetFocus(GetDlgItem(dialog, accept));
                return;
            }
            choice.name = name;
            choice.overwrite = confirming;
        } else {
            const int index = row();
            if (index < 0 || index >= int(names.size())) return;
            if (deleting && !confirming) {
                confirming = true;
                label(hint, "DELETE THIS SAVE?");
                label(accept, "CONFIRM DELETE");
                SetFocus(GetDlgItem(dialog, accept));
                return;
            }
            choice.name = names[index];
        }
        finished = true;
    }

    static INT_PTR CALLBACK process(HWND hwnd, UINT msg, WPARAM w, LPARAM l)
    {
        auto* p = reinterpret_cast<Picker*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
        // The save template sends a private message when Enter commits the edit.
        if (p && p->writing && msg == WM_USER + 218) {
            p->submit();
            return TRUE;
        }
        if (p && msg == WM_COMMAND) {
            const int id = LOWORD(w), event = HIWORD(w);
            if (id == back || id == IDCANCEL) p->finished = true;
            else if (id == edit && event == EN_CHANGE) p->reset();
            else if (id == p->list && (event == LBN_SELCHANGE || event == LBN_DBLCLK)) {
                const int row = p->row();
                p->reset();
                if (p->writing && row >= 0 && row < int(p->names.size())) {
                    SetDlgItemTextA(hwnd, edit, p->names[row].c_str());
                } else if (!p->writing && event == LBN_DBLCLK) p->submit();
            } else if ((id == p->accept || id == IDOK) && event == BN_CLICKED) p->submit();
            else return FALSE;
            return TRUE;
        }
        return OwnerDraw::Default_Dialog_Proc(hwnd, msg, w, l);
    }

    bool open()
    {
        std::string data;
        if (store_command(writing ? "list" : "list-all", nullptr, &data)) return false;
        std::istringstream input(data);
        for (std::string name; std::getline(input, name);) names.push_back(name);
        dialog = OwnerDraw::Begin_Dialog(writing ? 692 : deleting ? 693 : 183, process, 0);
        if (!dialog) return false;
        SetWindowLongPtrA(dialog, GWLP_USERDATA, LONG_PTR(this));
        label(title, writing ? "SAVE TRIAL" : deleting ? "DELETE TRIAL SAVE" : "LOAD TRIAL");
        label(back, "CANCEL");
        SetDlgItemTextA(dialog, 1685, "");
        reset();
        for (const auto& name : names) {
            const char* text = name == "/F6" ? i18n::translate("F6 / Disk save") : name.c_str();
            if (SendDlgItemMessageA(dialog, list, LB_ADDSTRING, 0, LPARAM(text)) < 0) return false;
        }
        if (writing) {
            window::set_edit_units(GetDlgItem(dialog, edit), 24);
        } else if (names.empty()) {
            label(hint, "NO NAMED SAVES");
            EnableWindow(GetDlgItem(dialog, accept), FALSE);
        } else SendDlgItemMessageA(dialog, list, LB_SETCURSEL, 0, 0);
        OwnerDraw::Display_Dialog(dialog);
        SetFocus(GetDlgItem(dialog, writing ? edit : names.empty() ? back : list));
        return window::repaint();
    }
};

#ifdef RA2_TEST_SLOTS
// Exercise the same SDL edit, selection, confirmation and cancel events as a player.
bool exercise(Picker& p)
{
    using events::push_key;
    const char* name = std::getenv("RA2_TEST_SLOT");
    const char* command = std::getenv("RA2_TEST_TRIAL_STORE");
    if (!name) return false;
    if (!command) command = "";
    const auto found = std::find(p.names.begin(), p.names.end(), name);
    if (!std::strcmp(command, "missing"))
        return p.names.empty() && !IsWindowEnabled(GetDlgItem(p.dialog, p.accept)) && push_key(SDL_SCANCODE_ESCAPE);
    if (p.writing && found == p.names.end()) {
        SDL_Event text{};
        text.type = SDL_EVENT_TEXT_EDITING;
        text.edit.text = "xun";
        if (!SDL_PushEvent(&text) || !push_key(SDL_SCANCODE_RETURN)) return false;
        text.type = SDL_EVENT_TEXT_INPUT;
        text.text.text = name;
        if (!SDL_PushEvent(&text)) return false;
        Windows_Message_Handler();
    } else {
        if (found == p.names.end()) return false;
        const int index = int(found - p.names.begin());
        SetFocus(GetDlgItem(p.dialog, p.list));
        for (int i = p.row(); i < index; ++i)
            if (!push_key(SDL_SCANCODE_DOWN)) return false;
        Windows_Message_Handler();
        if (p.row() != index) return false;
    }
    if (p.writing) {
        char value[128]{};
        GetDlgItemTextA(p.dialog, edit, value, sizeof(value));
        if (p.finished || std::strcmp(value, name)) return false;
        if (found != p.names.end()) {
            if (!push_key(SDL_SCANCODE_RETURN)) return false;
            Windows_Message_Handler();
            if (!p.confirming || p.finished) return false;
        }
    }
    if (p.deleting) {
        if (!push_key(SDL_SCANCODE_RETURN)) return false;
        Windows_Message_Handler();
        if (!p.confirming || p.finished) return false;
    }
    const bool cancel = !std::strcmp(command, "cancel") || !std::strcmp(command, "cancel-delete");
    return push_key(cancel ? SDL_SCANCODE_ESCAPE : SDL_SCANCODE_RETURN);
}
#endif
} // namespace

SlotMode options_menu(bool self_test, bool can_save)
{
    selected = SlotMode::none;
    save_allowed = can_save;
#ifdef RA2_TEST_SLOTS
    test_button = 0;
    if (self_test) {
        const char* op = std::getenv("RA2_TEST_TRIAL_STORE");
        test_button = !op ? back : std::strstr(op, "delete") ? menu_delete :
                      (!std::strcmp(op, "read") || !std::strcmp(op, "campaign")) ? menu_load : menu_save;
    }
#endif
    auto previous = window::set_mission_dialog(options_proc);
    Ingame_Menu_Dialog();
    window::set_mission_dialog(previous);
    return selected;
}

SlotChoice choose_slot(SlotMode mode, bool self_test, const bool& closing)
{
    if (mode != SlotMode::load && read_only()) return {{}, false, "SAVE READ ONLY"};
    Picker picker(mode);
    if (!picker.open()) return {{}, false, "DISK UNAVAILABLE"};
#ifdef RA2_TEST_SLOTS
    if (self_test && !exercise(picker)) return {{}, false, "DISK UNAVAILABLE"};
#endif
    const auto deadline = SDL_GetTicks() + 5000;
    while (MainWindow && !closing && IsWindowVisible(picker.dialog) && !picker.finished) {
        Windows_Message_Handler();
        if (self_test && SDL_GetTicks() > deadline) return {{}, false, "DISK UNAVAILABLE"};
        if (!picker.finished) SDL_Delay(8);
    }
    return picker.choice;
}
} // namespace ra2::trial
