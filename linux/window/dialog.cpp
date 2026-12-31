// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "resources.h"
#include "resource_ids.h"
#include <cctype>
#include <cstring>

using namespace ra2::window;

namespace {
constexpr char dialog_name[] = "#32770";
DLGPROC shortcut_dialog, sound_dialog, mission_dialog;
constexpr int back_button = 1670, save_button = 1735, load_button = 1039, delete_button = 1736;
constexpr int movie_dialog = 297, movie_list = 1860, play_movie = 1861;
constexpr int skirmish_dialog = 258, game_modes = 1771, use_map = 1733;

struct FileControls { int list, action; };

FileControls file_controls(unsigned resource)
{
    switch (resource) {
    case IDD_MISSION_SAVE: return {IDC_MISSION_SAVE_LIST, save_button};
    case IDD_MISSION_LOAD: return {IDC_MISSION_LOAD_LIST, load_button};
    case IDD_MISSION_DELETE: return {IDC_MISSION_DELETE_LIST, delete_button};
    default: return {};
    }
}

bool selected_map_item(HWND dialog, int id)
{
    auto list = GetDlgItem(dialog, id);
    if (!IsWindowVisible(list) || !IsWindowEnabled(list)) return false;
    const auto row = SendMessageA(list, LB_GETCURSEL, 0, 0);
    if (row < 0 || row >= SendMessageA(list, LB_GETCOUNT, 0, 0)) return false;
    // The engine reads pointers to the mode and map from the two rows.
    const auto data = SendMessageA(list, LB_GETITEMDATA, row, 0);
    return data && data != LB_ERR;
}

void focus_tab(HWND h)
{
    if (!h) return;
    SetFocus(h);
    if (SendMessageA(h, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL)
        SendMessageA(h, EM_SETSEL, 0, -1);
}

// NewEditHandler wants all keys and replaces the save Edit with a ListBox.
// Use the current control IDs. The skin redirects focus away from buttons,
// whose actions are still available with Enter and Escape.
void file_tab(HWND dialog, HWND from, FileControls controls)
{
    const int order[] = {IDC_MISSION_SAVE_DESC, controls.list, controls.action, back_button};
    const bool back = GetKeyState(VK_SHIFT) < 0;
    constexpr int count = std::size(order);
    int i = int(std::find(order, order + count, GetDlgCtrlID(from)) - order);
    if (i == count) i = back ? 0 : count - 1;
    for (int n = 0; n < count; ++n) {
        i = (i + (back ? count - 1 : 1)) % count;
        HWND next = GetDlgItem(dialog, order[i]);
        if (!IsWindowVisible(next) || !IsWindowEnabled(next)) continue;
        auto item = find(next);
        if (item && item->kind == Kind::button && !item->native()) continue;
        focus_tab(next);
        desktop().refresh = true;
        return;
    }
}

// Template 258 lists some columns before the other rows. Preserve the
// original child order for hit testing and navigate the table by row.
void skirmish_tab(HWND h, HWND from)
{
    constexpr int order[] = {
        // Name / difficulty, country, colour, start, team
        1696, 1697, 1698, 1699, 1901,
        1291, 1296, 1314, 1700, 1902,
        1294, 1299, 1315, 1701, 1903,
        1302, 1310, 1316, 1702, 1904,
        1306, 1300, 1317, 1703, 1905,
        1307, 1311, 1318, 1704, 1906,
        1308, 1312, 1319, 1706, 1907,
        1309, 1313, 1320, 1707, 1908,
        // Options and sliders, then Choose map, Start, Back
        1358, 1321, 1683, 1297, 1686, 1292, 1690, 1693, 1450, 1559, 1472
    };
    if (composing(from)) return;
    // A mouse-opened owner-draw popup can retain capture even after
    // focus moves. Dismiss it without committing a highlighted row.
    auto drop = find(GetCapture());
    if (drop && drop->combo_popup() && drop->parent == h)
        SendMessageA(drop->handle, WM_CANCELMODE, 0, 0);
    const bool back = GetKeyState(VK_SHIFT) < 0;
    constexpr int count = std::size(order);
    int i = int(std::find(order, order + count, GetDlgCtrlID(from)) - order);
    if (i == count) i = back ? 0 : count - 1;
    for (int n = 0; n < count; ++n) {
        i = (i + (back ? count - 1 : 1)) % count;
        HWND next = GetDlgItem(h, order[i]);
        if (IsWindowVisible(next) && IsWindowEnabled(next)) {
            focus_tab(next);
            desktop().refresh = true;
            return;
        }
    }
}

LRESULT cancel_dialog(const Window& dlg, bool escape)
{
    HWND button = GetDlgItem(dlg.handle, IDCANCEL);
    int id = IDCANCEL;
    if (!button && dlg.cancel_button && GetParent(dlg.cancel_button) == dlg.handle) {
        button = dlg.cancel_button;
        id = GetDlgCtrlID(button);
    }
    if (button && (!IsWindowEnabled(button) || !IsWindowVisible(button))) return TRUE;
    if (escape && button && id == IDCANCEL) return SendMessageA(button, BM_CLICK, 0, 0);
    // Owner-draw buttons can subclass BM_CLICK. Deliver the same notification
    // their mouse handler sends directly to the dialog.
    return SendMessageA(dlg.handle, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), LPARAM(button));
}

LRESULT CALLBACK dialog_proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    auto dlg = find(h);
    if (!dlg) return 0;
    if (dlg->dialog) {
        const auto handled = dlg->dialog(h, msg, w, l);
        if (handled || !find(h) || dlg->ended || msg == WM_INITDIALOG) return handled;
    }
    switch (msg) {
    case WM_INITDIALOG: return TRUE;
    case WM_SHOWWINDOW:
        if (w && dlg->resource == IDD_MISSION_SAVE && dlg->native() &&
            (GetFocus() == h || !within(h, GetFocus()))) focus_tab(GetDlgItem(h, IDC_MISSION_SAVE_DESC));
        break;
    case WM_CLOSE:
        return cancel_dialog(*dlg, false);
    case WM_COMMAND:
        // Scenario_DlgProc commits both lists and exits WS_Wait_Dialog
        // only through Use Map. A plain EndDialog would leave it waiting.
        if (dlg->resource == IDD_MAPGEN_FS &&
            (w == IDOK || w == MAKEWPARAM(IDC_SELECTMAP_LIST, LBN_DBLCLK))) {
            auto button = GetDlgItem(h, use_map);
            if (IsWindowVisible(button) && IsWindowEnabled(button) &&
                selected_map_item(h, game_modes) && selected_map_item(h, IDC_SELECTMAP_LIST))
                SendMessageA(h, WM_COMMAND, MAKEWPARAM(use_map, BN_CLICKED), LPARAM(button));
            return TRUE;
        }
        // The original movie picker waits for the Play button's command.
        // Other users of template 297 handle Enter and double-click above.
        if (dlg->resource == movie_dialog && (w == IDOK || w == MAKEWPARAM(movie_list, LBN_DBLCLK))) {
            auto button = GetDlgItem(h, play_movie);
            if (IsWindowVisible(button) && IsWindowEnabled(button))
                SendMessageA(h, WM_COMMAND, MAKEWPARAM(play_movie, BN_CLICKED), LPARAM(button));
            return TRUE;
        }
        // Let the dialog handle IDOK/IDCANCEL first. The audio library
        // reuses template 184 but its Back button saves and Esc cancels.
        // The in-game procedure waits for the actual Play or Back command.
        if (dlg->resource == IDD_SOUND_OPTIONS_DIALOG && desktop().modal != h &&
            !l && (w == IDOK || w == IDCANCEL) && !GetDlgItem(h, int(w))) {
            if (w == IDOK) {
                const auto list = GetDlgItem(h, IDC_SOUND_TRACKLIST);
                if (GetFocus() != list || !IsWindowEnabled(list) || !IsWindowVisible(list)) return TRUE;
                const auto row = SendMessageA(list, LB_GETCURSEL, 0, 0);
                if (row < 0 || row >= SendMessageA(list, LB_GETCOUNT, 0, 0)) return TRUE;
            }
            const int id = w == IDOK ? IDC_SOUND_PLAY : back_button;
            auto button = GetDlgItem(h, id);
            if (IsWindowVisible(button) && IsWindowEnabled(button))
                SendMessageA(h, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), LPARAM(button));
            return TRUE;
        }
        // Modeless game pages with a Back button wait on their own
        // result variable. An unhandled Enter must not hide the window
        // underneath that loop. Leave modal dialogs and real buttons alone.
        if (w == IDOK && !l && dlg->default_id == IDOK && !GetDlgItem(h, IDOK) &&
            (dlg->style & WS_CHILD) && desktop().modal != h) {
            auto back = find(GetDlgItem(h, back_button));
            if (back && back->kind == Kind::button) return TRUE;
        }
        if (!HIWORD(w) && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL))
            return EndDialog(h, LOWORD(w));
        break;
    case DM_GETDEFID:
        if (GetDlgItem(h, dlg->default_id)) return MAKELRESULT(dlg->default_id, DC_HASDEFID);
        return 0;
    case DM_SETDEFID:
        dlg->default_id = w;
        changed(*dlg);
        return TRUE;
    case WM_NEXTDLGCTL:
        focus_tab(l ? HWND(w) : GetNextDlgTabItem(h, GetFocus(), w != 0));
        return TRUE;
    case WM_DELETEITEM: {
        // The game keeps its per-row WinNode in the subclass of the control.
        auto item = reinterpret_cast<DELETEITEMSTRUCT*>(l);
        if (item && GetParent(item->hwndItem) == h)
            return SendMessageA(item->hwndItem, msg, w, l);
        break;
    }
    }
    return DefWindowProcA(h, msg, w, l);
}

bool mnemonic(const Window& dialog, WPARAM key)
{
    for (HWND h : dialog.children) {
        auto item = find(h);
        if (!item || !item->visible || !item->enabled) continue;
        auto& text = item->title;
        for (size_t i = 0; i + 1 < text.size(); ++i) {
            if (text[i] != '&') continue;
            if (std::toupper(static_cast<unsigned char>(text[++i])) != int(key)) continue;
            if (item->kind == Kind::button) SendMessageA(h, BM_CLICK, 0, 0);
            else focus_tab(GetNextDlgTabItem(dialog.handle, h, FALSE));
            return true;
        }
    }
    return false;
}

template<class Create>
INT_PTR run_modal(HWND parent, Create create)
{
    auto& d = desktop();
    const HWND previous = d.modal, focus = GetFocus(), active = GetActiveWindow();
    const bool enabled = IsWindowEnabled(parent);
    if (enabled) EnableWindow(parent, FALSE);
    HWND h = create();
    auto dlg = find(h);
    if (dlg) {
        d.modal = h;
        if (!dlg->ended) {
            ShowWindow(h, SW_SHOW);
            SetActiveWindow(h);
            if (!within(h, GetFocus())) SetFocus(h);
        }
        bool idle = false;
        while (!dlg->ended && find(h)) {
            MSG msg;
            if (!PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (!idle && !(dlg->style & DS_NOIDLEMSG))
                    SendMessageA(parent, WM_ENTERIDLE, MSGF_DIALOGBOX, LPARAM(h));
                idle = true;
                SDL_Delay(2);
                continue;
            }
            idle = false;
            if (msg.message == WM_QUIT) {
                PostQuitMessage(msg.wParam);
                dlg->result = IDCANCEL;
                break;
            }
            if (!IsDialogMessageA(h, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
        }
        DestroyWindow(h);
        d.modal = previous;
    }
    if (enabled) EnableWindow(parent, TRUE);
    if (IsWindow(active)) SetActiveWindow(active);
    if (IsWindow(focus)) SetFocus(focus);
    else if (IsWindow(parent)) SetFocus(parent);
    refresh_controls();
    return dlg ? dlg->result : -1;
}
} // namespace

DLGPROC ra2::window::set_shortcut_dialog(DLGPROC handler)
{
    auto previous = shortcut_dialog;
    shortcut_dialog = handler;
    return previous;
}

DLGPROC ra2::window::set_sound_dialog(DLGPROC handler)
{
    auto previous = sound_dialog;
    sound_dialog = handler;
    return previous;
}

DLGPROC ra2::window::set_mission_dialog(DLGPROC handler)
{
    auto previous = mission_dialog;
    mission_dialog = handler;
    return previous;
}

HWND WINAPI CreateDialogIndirectParamA(HINSTANCE module, LPCDLGTEMPLATEA data, HWND parent,
                                      DLGPROC proc, LPARAM arg)
{
    const auto t = ra2::resources::dialog(data);
    if (!t) { SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND); return nullptr; }
    if (!desktop().classes.count(dialog_name)) {
        WNDCLASSA wc{};
        wc.hInstance = module;
        wc.lpfnWndProc = dialog_proc;
        wc.lpszClassName = dialog_name;
        if (!RegisterClassA(&wc)) return nullptr;
    }
    // The game's 533x369 template is designed for an 800x600 display.
    // Use the same coordinate scale for every control, including negative offsets.
    auto dx = [](int n) { return MulDiv(n, 6, 4); };
    auto dy = [](int n) { return MulDiv(n, 13, 8); };
    HWND h = CreateWindowExA(t->exstyle, dialog_name, t->title, t->style & ~WS_VISIBLE,
                             dx(t->x), dy(t->y), dx(t->width), dy(t->height),
                             parent, nullptr, module, nullptr);
    auto dlg = find(h);
    if (!dlg) return nullptr;
    if (t->id == IDD_OPT_KEYBOARD && shortcut_dialog) proc = shortcut_dialog;
    if (t->id == IDD_SOUND_OPTIONS_DIALOG && sound_dialog) proc = sound_dialog;
    if (t->id == IDD_OPT_CTRL_SP && mission_dialog) proc = mission_dialog;
    dlg->dialog = proc;
    dlg->resource = t->id;
    const auto file = file_controls(t->id);
    const bool files = file.action != 0;
    if (files) dlg->default_id = file.action;
    const bool resume = t->id == IDD_OPT_CTRL_SP || t->id == IDD_MISSION_ABORT ||
                        t->id == IDD_OPT_CTRL_GAME_MP;
    for (unsigned i = 0; i < t->count; ++i) {
        const auto& c = t->controls[i];
        auto item = CreateWindowExA(c.exstyle, c.class_name, c.title, c.style,
                                    dx(c.x), dy(c.y), dx(c.width), dy(c.height),
                                    h, reinterpret_cast<HMENU>(c.id), module, nullptr);
        if (!item) { DestroyWindow(h); return nullptr; }
        auto control = find(item);
        control->resource = t->id;
        control->template_id = c.id;
        control->template_title = c.title;
        // The skinned ListBoxCtrlProc returns focus to its old owner without WS_TABSTOP.
        if ((dlg->confirmation() && control->kind == Kind::button) ||
            (files && c.id == file.list) ||
            (t->id == IDD_MAPGEN_FS && (c.id == game_modes || c.id == IDC_SELECTMAP_LIST)))
            control->style |= WS_TABSTOP;
        // The owner-drawn Main Menu button commits IDD_OPT_MAIN. Sending
        // IDOK instead hides the dialog without completing the engine's loop.
        if (control->kind == Kind::button && ((c.style & button_mask) == BS_DEFPUSHBUTTON ||
            (t->id == IDD_OPT_MAIN && c.id == back_button)))
            dlg->default_id = c.id;
        // The same ID is used by Quit, Back and MainMenu in other templates.
        // Inspect the original label before WM_INITDIALOG localizes it.
        if (c.id == IDC_CANCEL && control->kind == Kind::button && c.title &&
            (!std::strcmp(c.title, "GUI:Cancel") ||
             (t->id == skirmish_dialog && !std::strcmp(c.title, "GUI:Back"))))
            dlg->cancel_button = item;
        if (t->id == 268 && c.id == 1059) { // GUI:Return in Restate_Mission
            dlg->cancel_button = item;
            dlg->default_id = c.id;
        }
        // The campaign picker, single player and media pages wait for Back.
        // Hiding them via IDCANCEL leaves the parent waiting.
        const bool return_page = t->id == IDD_CAMPAIGN || t->id == 256 || t->id == 257 || t->id == movie_dialog;
        if ((files || resume || return_page) && c.id == back_button && control->kind == Kind::button)
            dlg->cancel_button = item;
        // The session record and game packets reserve 20 bytes for the
        // player name, including its terminator. Owner edits also apply
        // the game's UTF-16 limit independently.
        if ((t->id == skirmish_dialog && c.id == 1696) ||
            (t->id == IDD_MPLAYER_GAME_LIST && c.id == IDC_YOURNAME)) control->limit = 19;
        if (t->id == IDD_MISSION_SAVE && c.id == IDC_MISSION_SAVE_DESC) control->wide_limit = 79;
    }
    if (dlg->confirmation()) {
        dlg->cancel_button = GetDlgItem(h, IDCANCEL);
        dlg->default_id = IDCANCEL;
    }
    HWND first = GetNextDlgTabItem(h, nullptr, FALSE);
    const bool set_focus = SendMessageA(h, WM_INITDIALOG, WPARAM(first), arg) != 0;
    if (!find(h)) return nullptr;
    if (!dlg->ended) {
        // Without the game's skin the full-page in-game menus stay at
        // their original 800x600 size. Center them in the logical viewport.
        const bool page = t->width == 533 && t->height == 369 && !t->x && !t->y;
        const bool prompt = t->width == 300 && GetDlgItem(h, IDC_MSGBOX_TEXT);
        if (dlg->native() && parent && (page || prompt)) {
            RECT area{};
            if (GetClientRect(parent, &area) && (!page || area.right > 800 || area.bottom > 600))
                SetWindowPos(h, nullptr, std::max(0L, (area.right - dx(t->width)) / 2L),
                             std::max(0L, (area.bottom - dy(t->height)) / 2L), 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (t->id == IDD_MSGBOX_3) {
                dlg->cancel_button = GetDlgItem(h, IDC_MSGBOX_OK);
                dlg->default_id = IDC_MSGBOX_OK;
            }
        }
        // Without the owner-draw art OwnerDraw::Show_Dialog leaves the original
        // RC controls in place. Supply the tab order and save field limit
        // that would otherwise be installed by the game's subclass.
        if (dlg->native() && (files || t->id == IDD_OPT_KEYBOARD)) {
            for (auto child : dlg->children) {
                auto c = find(child);
                if (c && (c->kind == Kind::edit || c->kind == Kind::list || c->kind == Kind::combo ||
                    c->kind == Kind::hotkey || (c->kind == Kind::button && c->button_type() == BS_OWNERDRAW)))
                    c->style |= WS_TABSTOP;
            }
        }
        if (set_focus && first) focus_tab(first);
        if (t->style & WS_VISIBLE) ShowWindow(h, SW_SHOW);
    }
    return h;
}

HWND WINAPI CreateDialogParamA(HINSTANCE module, LPCSTR name, HWND parent, DLGPROC proc, LPARAM arg)
{
    auto info = FindResourceA(module, name, RT_DIALOG);
    if (!info) return nullptr;
    auto data = static_cast<LPCDLGTEMPLATEA>(LockResource(LoadResource(module, info)));
    return data ? CreateDialogIndirectParamA(module, data, parent, proc, arg) : nullptr;
}

BOOL WINAPI EndDialog(HWND h, INT_PTR result)
{
    auto dlg = find(h);
    if (!dlg || dlg->kind != Kind::dialog) return FALSE;
    dlg->ended = true;
    dlg->result = result;
    ShowWindow(h, SW_HIDE);
    return TRUE;
}

BOOL WINAPI IsDialogMessageA(HWND h, MSG* msg)
{
    auto dlg = find(h);
    if (!msg || !dlg || dlg->ended || !within(h, msg->hwnd)) return FALSE;
    if (combo_popup_key(*msg)) return TRUE;
    if (msg->message == WM_SYSKEYDOWN) return mnemonic(*dlg, msg->wParam);
    if (msg->message != WM_KEYDOWN) return FALSE;
    auto item = find(msg->hwnd);
    if (item && !item->preedit.empty() && (msg->wParam == VK_RETURN || msg->wParam == VK_ESCAPE))
        return TRUE;
    if (dlg->confirmation()) {
        const auto key = msg->wParam;
        if (key == VK_TAB || key == VK_LEFT || key == VK_RIGHT || key == VK_UP || key == VK_DOWN) {
            const bool back = key == VK_LEFT || key == VK_UP || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
            focus_tab(GetNextDlgTabItem(h, GetFocus(), back));
            desktop().refresh = true;
            return TRUE;
        }
        if (key == VK_RETURN || key == VK_ESCAPE || key == VK_SPACE) {
            // A key held across a dialog change is not a new decision.
            if (msg->lParam & (1L << 30)) return TRUE;
            HWND choice = dlg->cancel_button;
            if (key != VK_ESCAPE && item && item->kind == Kind::button && item->parent == h &&
                GetFocus() == item->handle) choice = item->handle;
            if (IsWindowEnabled(choice) && IsWindowVisible(choice))
                SendMessageA(h, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(choice), BN_CLICKED), LPARAM(choice));
            return TRUE;
        }
    }
    const auto file = file_controls(dlg->resource);
    if (file.action && msg->wParam == VK_TAB) {
        if (!composing(msg->hwnd)) file_tab(h, msg->hwnd, file);
        return TRUE;
    }
    if (file.action && msg->wParam == VK_RETURN) {
        // Holding Enter must not accept the follow-up overwrite/delete prompt.
        if (msg->lParam & (1L << 30)) return TRUE;
        if (msg->hwnd == GetDlgItem(h, back_button)) {
            cancel_dialog(*dlg, true);
            return TRUE;
        }
        auto button = GetDlgItem(h, file.action);
        if (!IsWindowEnabled(button) || !IsWindowVisible(button)) return TRUE;
        if (file.action != save_button) {
            auto list = GetDlgItem(h, file.list);
            const auto row = SendMessageA(list, LB_GETCURSEL, 0, 0);
            if (!IsWindowEnabled(list) || row < 0 || row >= SendMessageA(list, LB_GETCOUNT, 0, 0)) return TRUE;
        }
        // Use the engine's own button action, including its confirmation.
        // IDOK would just hide the dialog while LoadOptionsClass keeps waiting.
        if (file.action == save_button && msg->hwnd == GetDlgItem(h, IDC_MISSION_SAVE_DESC))
            SendMessageA(h, WM_USER + 218, 0, LPARAM(msg->hwnd));
        else SendMessageA(button, BM_CLICK, 0, 0);
        return TRUE;
    }
    // Handle Tab before NewEditHandler claims all keys.
    if (msg->wParam == VK_TAB && dlg->skirmish_setup() && (msg->hwnd == h || GetParent(msg->hwnd) == h)) {
        skirmish_tab(h, msg->hwnd);
        return TRUE;
    }
    if (msg->wParam == VK_SPACE && item && item->kind == Kind::button && item->toggle() &&
        !item->native() && dlg->skirmish_setup()) {
        // The engine checkbox keeps its own state, sound and notification.
        if (item->enabled && !(msg->lParam & (1L << 30)))
            SendMessageA(item->handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(8,8));
        return TRUE;
    }
    // NewEditHandler claims all keys. Esc still activates Back while
    // editing the player name, or Cancel in the save prompt.
    if (msg->wParam == VK_ESCAPE && item && item->owner_edit &&
        (dlg->resource == IDD_MISSION_SAVE || dlg->resource == skirmish_dialog)) {
        cancel_dialog(*dlg, true);
        return TRUE;
    }
    const auto code = SendMessageA(msg->hwnd, WM_GETDLGCODE, msg->wParam, LPARAM(msg));
    if (code & DLGC_WANTMESSAGE) return FALSE;
    switch (msg->wParam) {
    case VK_TAB:
        if (code & DLGC_WANTTAB) return FALSE;
        focus_tab(GetNextDlgTabItem(h, GetFocus(), GetKeyState(VK_SHIFT) < 0));
        return TRUE;
    case VK_ESCAPE:
        cancel_dialog(*dlg, true);
        return TRUE;
    case VK_RETURN: {
        HWND button = nullptr;
        if (dlg->resource == IDD_OPT_KEYBOARD && item && item->kind == Kind::hotkey &&
            (item->position || item->hotkey_cleared))
            button = GetDlgItem(h, IDC_KEY_ASSIGN);
        if (item && item->kind == Kind::button && !item->toggle()) button = item->handle;
        int id = dlg->default_id;
        if (!button) button = GetDlgItem(h, id);
        // Focus can return to the page itself after Alt+Tab. These menus
        // wait for their own command, so a synthetic IDOK would hide the
        // page without advancing the engine. Keep real/default buttons.
        if (!button && id == IDOK && (dlg->resource == IDD_MAIN_MENU || dlg->resource == IDD_CAMPAIGN ||
                                     dlg->resource == 256 || dlg->resource == 257)) return TRUE;
        if (!button) SendMessageA(h, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
        else if (IsWindowEnabled(button)) SendMessageA(button, BM_CLICK, 0, 0);
        return TRUE;
    }
    }
    return FALSE;
}

BOOL WINAPI LockWindowUpdate(HWND h)
{
    auto& d = desktop();
    if (h && (d.locked || !find(h))) return FALSE;
    d.locked = h;
    if (!h) refresh_controls();
    return TRUE;
}

INT_PTR WINAPI DialogBoxParamA(HINSTANCE module, LPCSTR name, HWND parent, DLGPROC proc, LPARAM arg)
{
    return run_modal(parent, [&] { return CreateDialogParamA(module, name, parent, proc, arg); });
}

INT_PTR WINAPI DialogBoxIndirectParamA(HINSTANCE module, LPCDLGTEMPLATEA t, HWND parent, DLGPROC proc, LPARAM arg)
{
    return run_modal(parent, [&] { return CreateDialogIndirectParamA(module, t, parent, proc, arg); });
}
