// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_options.h"
#include <algorithm>
#include <arpa/inet.h>
#include <functional>
#include <ifaddrs.h>
#include <memory>
#include <net/if.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>
#include "always.h"
#include "input_events.h"
#include "msgloop.h"
#include "network_dialog.h"
#include "screen.h"
#include "windlg.h"
#include "../audio/library.h"
#include "../net/ipx_addresses.h"
#include <commctrl.h>

namespace OwnerDraw {
HWND Begin_Dialog(int, DLGPROC, int);
void End_Dialog(HWND);
int Default_Dialog_Proc(HWND, UINT, WPARAM, LPARAM);
void Display_Dialog(HWND);
}

namespace ra2::game {
namespace {
using Result = LanOptionsResult;
using namespace pixels;
constexpr int mode = 1492, local = 1491, peers = 1495, status = 17188, adapter = 17302;
constexpr char local_env[] = "RA2_IPX_LOCAL", peers_env[] = "RA2_IPX_PEERS";

// Duel reads the process environment. SDL also keeps a copy for the
// child process that runs the scout and base trials.
using Value = std::optional<std::string>;
Value read(const char* name)
{
    if (auto* value = std::getenv(name)) return std::string(value);
    return {};
}

bool set(const char* name, const Value& value)
{
    auto* env = SDL_GetEnvironment();
    if (!env) return false;
    if (value) return !setenv(name, value->c_str(), 1) &&
                      SDL_SetEnvironmentVariable(env, name, value->c_str(), true);
    return !unsetenv(name) && (!SDL_GetEnvironmentVariable(env, name) || SDL_UnsetEnvironmentVariable(env, name));
}

struct Addresses {
    Value here = read(local_env), others = read(peers_env);
    bool manual() const { return (here && !here->empty()) || (others && !others->empty()); }

    bool apply() const
    {
        Addresses previous;
        if (set(local_env, here) && set(peers_env, others)) return true;
        set(local_env, previous.here);
        set(peers_env, previous.others);
        return false;
    }
};

struct LocalAddress {
    std::string ip, label;
};
using LocalAddresses = std::vector<LocalAddress>;

LocalAddresses list_addresses(const ifaddrs* first)
{
    LocalAddresses result;
    for (auto* item = first; item; item = item->ifa_next) {
        if (!(item->ifa_flags & IFF_UP) || (item->ifa_flags & IFF_LOOPBACK) ||
            !item->ifa_addr || item->ifa_addr->sa_family != AF_INET) continue;
        const auto ip = reinterpret_cast<const sockaddr_in*>(item->ifa_addr)->sin_addr;
        if ((ntohl(ip.s_addr) >> 24) == 127) continue; // Still allowed in the edit box.
        if ((item->ifa_flags & IFF_BROADCAST) && item->ifa_broadaddr &&
            item->ifa_broadaddr->sa_family == AF_INET &&
            reinterpret_cast<const sockaddr_in*>(item->ifa_broadaddr)->sin_addr.s_addr == ip.s_addr)
            continue;
        char text[INET_ADDRSTRLEN]{};
        // With no peers supplied the transport reports 'peers' only if
        // the local field itself is valid. Keep its private IPv4 limits.
        if (!inet_ntop(AF_INET, &ip, text, sizeof(text)) ||
            ipx::check_addresses(text, nullptr) != ipx::AddressIssue::peers) continue;
        if (std::any_of(result.begin(), result.end(), [&](const auto& entry) { return entry.ip == text; }))
            continue;
        std::string label = text;
        if (item->ifa_name && *item->ifa_name) label += std::string("  ") + item->ifa_name;
        result.push_back({text, label});
    }
    return result;
}

LocalAddresses system_addresses()
{
    ifaddrs* first = nullptr;
    if (getifaddrs(&first) != 0) return {};
    std::unique_ptr<ifaddrs, decltype(&freeifaddrs)> owned(first, freeifaddrs);
    return list_addresses(owned.get());
}

struct Dialog {
    explicit Dialog(std::function<LocalAddresses()> reader) : read_addresses(reader) {}
    std::function<LocalAddresses()> read_addresses;
    LocalAddresses choices;
    Screen screen{800,600};
    HWND handle = nullptr;
    std::optional<Result> result;
    bool repaint = false;

    ~Dialog() { if (handle) OwnerDraw::End_Dialog(handle); }
    bool manual() const { return SendDlgItemMessageA(handle, mode, CB_GETCURSEL, 0, 0) == 1; }

    bool paint()
    {
        const bool custom = manual();
        return screen.draw([&](Canvas c) {
            c.box(0,0,800,600,dark);
            c.box(624,0,176,600,rgb(0x121f2b));
            c.box(624,0,1,600,border);
            c.box(639,138,156,3,cyan);
            c.box(42,48,48,4,cyan);
            c.label(42,72,"LAN ADDRESSES",paper,4);
            c.label(42,140,"CONNECTION MODE",muted,1);
            if (custom) {
                c.label(42,225,"LOCAL IPV4",muted,1);
                c.label(288,225,"NETWORK ADAPTER",muted,1);
                c.label(42,305,"PEER IPV4 ADDRESSES",muted,1);
                c.label(42,385,"ENTER 1-7 ADDRESSES WITH COMMAS AND NO SPACES",paper,1);
                c.label(42,407,"USE PRIVATE IPV4 ADDRESSES OR LOOPBACK ADDRESSES",paper,1);
                c.label(42,429,"SWAP LOCAL AND PEER ADDRESSES ON THE SECOND COMPUTER",paper,1);
            } else {
                c.label(42,264,"TWO WINDOWS ON THIS COMPUTER",cyan);
                c.label(42,318,"START TWO COPIES OF THE GAME",paper,1);
                c.label(42,345,"HOST IN ONE WINDOW AND JOIN FROM THE OTHER",paper,1);
                c.label(42,372,"CHOOSE THE SAME PORT AND MATCH SETTINGS",paper,1);
            }
            c.box(42,486,530,1,border);
            c.label(42,506,"CHANGES LAST UNTIL YOU EXIT THE GAME",muted,1);
        });
    }

    void fill_picker(bool open)
    {
        // Read local interfaces only on an explicit mouse or F4 request.
        // Refresh each time, since an adapter can change during a game.
        choices = open && manual() ? read_addresses() : LocalAddresses{};
        auto box = GetDlgItem(handle, adapter);
        SendMessageA(box, CB_RESETCONTENT, 0, 0);
        const char* prompt = open && choices.empty() ? "No LAN address found" : "Choose IPv4 (F4)";
        SendMessageA(box, CB_ADDSTRING, 0, LPARAM(prompt));
        for (const auto& entry : choices) SendMessageA(box, CB_ADDSTRING, 0, LPARAM(entry.label.c_str()));
        SendMessageA(box, CB_SETCURSEL, 0, 0);
    }

    void show_fields()
    {
        for (auto id : {local, peers, adapter}) ShowWindow(GetDlgItem(handle, id), manual() ? SW_SHOW : SW_HIDE);
        SetDlgItemTextA(handle, status, "");
        repaint = true;
    }

    void apply()
    {
        Addresses next{std::nullopt, std::nullopt};
        if (manual()) {
            char own[32]{}, other[128]{};
            GetDlgItemTextA(handle, local, own, sizeof(own));
            GetDlgItemTextA(handle, peers, other, sizeof(other));
            auto issue = ipx::check_addresses(own, other);
            if (issue != ipx::AddressIssue::none) {
                const bool invalid_local = issue == ipx::AddressIssue::local;
                const char* message = "Enter comma-separated peer addresses without spaces";
                switch (issue) {
                case ipx::AddressIssue::local: message = "Enter a local IPv4 address ending in 1-254"; break;
                case ipx::AddressIssue::duplicate: message = "All local and peer addresses must be different"; break;
                case ipx::AddressIssue::limit: message = "Enter at most 7 peer addresses"; break;
                case ipx::AddressIssue::mixed: message = "Do not mix loopback and private network addresses"; break;
                default: break;
                }
                SetDlgItemTextA(handle, status, message);
                auto edit = GetDlgItem(handle, invalid_local ? local : peers);
                SetFocus(edit);
                SendMessageA(edit, EM_SETSEL, 0, -1);
                return;
            }
            next = {own, other};
        }
        if (next.apply()) result = Result::applied;
        else SetDlgItemTextA(handle, status, "Could not update LAN addresses");
    }

    static INT_PTR CALLBACK process(HWND window, UINT msg, WPARAM w, LPARAM l)
    {
        auto* d = reinterpret_cast<Dialog*>(GetWindowLongPtrA(window, GWLP_USERDATA));
        if (d && msg == WM_COMMAND) {
            const auto id = LOWORD(w);
            if (id == mode && (HIWORD(w) == CBN_SELCHANGE || HIWORD(w) == CBN_SELENDCANCEL)) { d->show_fields(); return TRUE; }
            if (id == adapter) {
                if (HIWORD(w) == CBN_DROPDOWN) d->fill_picker(true);
                else if (HIWORD(w) == CBN_CLOSEUP) d->fill_picker(false);
                else if (HIWORD(w) == CBN_SELENDOK && d->manual()) {
                    const int row = SendDlgItemMessageA(window, adapter, CB_GETCURSEL, 0, 0);
                    if (row > 0 && row <= int(d->choices.size()))
                        SetDlgItemTextA(window, local, d->choices[row - 1].ip.c_str());
                }
                return TRUE;
            }
            if ((id == local || id == peers) && HIWORD(w) == EN_CHANGE)
                SetDlgItemTextA(window, status, "");
            if (HIWORD(w) == BN_CLICKED) {
                if (id == IDOK) d->apply();
                else if (id == IDCANCEL) d->result = Result::back;
                else return FALSE;
                return TRUE;
            }
        }
        return OwnerDraw::Default_Dialog_Proc(window, msg, w, l);
    }

    bool open()
    {
        if (!screen.frame()) return false;
        handle = OwnerDraw::Begin_Dialog(215, process, 0);
        if (!handle) return false;
        SetWindowLongPtrA(handle, GWLP_USERDATA, LONG_PTR(this));
        for (auto h = GetWindow(handle, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) ShowWindow(h, SW_HIDE);
        auto place = [&](int id, int x, int y, int w, int h, const char* text) {
            auto item = GetDlgItem(handle, id);
            if (!item || !MoveWindow(item, x, y, w, h, FALSE)) return false;
            if (text) SetWindowTextA(item, text);
            ShowWindow(item, SW_SHOW);
            return true;
        };
        // Keep validation errors separate from the menu's hover tip.
        SetWindowLongA(GetDlgItem(handle, 1685), GWL_ID, status);
        const Addresses current;
        // Allow one extra byte so an overlong address fails validation
        // instead of being shortened to a different valid destination.
        SendDlgItemMessageA(handle, local, EM_LIMITTEXT, 16, 0);
        SendDlgItemMessageA(handle, peers, EM_LIMITTEXT, 112, 0);
        for (auto* label : {"This computer", "Manual IPv4"})
            SendDlgItemMessageA(handle, mode, CB_ADDSTRING, 0, LPARAM(label));
        SendDlgItemMessageA(handle, mode, CB_SETITEMHEIGHT, WPARAM(-1), 23);
        SendDlgItemMessageA(handle, mode, CB_SETITEMHEIGHT, 0, 20);
        SendDlgItemMessageA(handle, mode, CB_SETCURSEL, current.manual() ? 1 : 0, 0);
        if (!place(1684,638,1,162,21,"LAN addresses") ||
            !place(IDOK,638,198,162,37,"Apply") || !place(IDCANCEL,638,562,162,37,"Cancel") ||
            !place(mode,42,161,340,67,nullptr) || !place(status,42,550,562,26,"") ||
            !place(local,42,246,226,27,current.here ? current.here->c_str() : "") ||
            !place(peers,42,326,530,27,current.others ? current.others->c_str() : "")) return false;
        auto box = CreateWindowExA(0, "ComboBox", "", WS_CHILD | CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,
                                   288,246,284,167, handle, HMENU(adapter), GetModuleHandleA(nullptr), nullptr);
        if (!box) return false;
        SendMessageA(box, CB_SETITEMHEIGHT, WPARAM(-1), 23);
        SendMessageA(box, CB_SETITEMHEIGHT, 0, 20);
        fill_picker(false);
        // Tab still goes directly from the local address to the peer list.
        NetworkDialog::tab_order(handle, {mode, local, peers, adapter, IDOK, IDCANCEL});
        show_fields();
        if (!paint()) return false;
        OwnerDraw::Display_Dialog(handle);
        SetFocus(GetDlgItem(handle, mode));
        return window::repaint();
    }

    Result run()
    {
        while (MainWindow && IsWindowVisible(handle) && !result) {
            Windows_Message_Handler();
            if (auto* music = audio::Library::current()) music->poll();
            if (repaint && !result) {
                if (!paint() || !window::repaint()) return Result::error;
                repaint = false;
            }
            if (!result) SDL_Delay(8);
        }
        return MainWindow ? result.value_or(Result::back) : Result::leave;
    }
};
} // namespace

LanOptionsResult lan_options()
{
    Dialog dialog(system_addresses);
    return dialog.open() ? dialog.run() : Result::error;
}

bool exercise_lan_options()
{
    struct Restore { Addresses saved; ~Restore() { saved.apply(); } } restore;
    const Addresses automatic{std::nullopt, std::nullopt};
    // Synthetic interfaces only. Opening or exercising this dialog in the
    // test never queries the machine's adapters, even in manual mode.
    const char* first = "10.0.0.7";
    const char* second = "192.168.10.8";
    int reads = 0;
    bool empty = false;
    auto reader = [&]() {
        ++reads;
        if (empty) return list_addresses(nullptr);
        const char* ips[] = {first, first, second, "127.0.0.1", "10.0.0.9", "10.0.0.127",
                             "224.0.0.1", "10.0.0.255", "10.0.0.10", "10.0.0.11"};
        constexpr size_t count = sizeof(ips) / sizeof(*ips);
        char name[] = "test0";
        sockaddr_in addresses[count]{};
        ifaddrs entries[count]{};
        for (size_t i = 0; i < count; ++i) {
            addresses[i].sin_family = AF_INET;
            inet_pton(AF_INET, ips[i], &addresses[i].sin_addr);
            entries[i].ifa_name = name;
            entries[i].ifa_addr = reinterpret_cast<sockaddr*>(&addresses[i]);
            entries[i].ifa_flags = IFF_UP;
            entries[i].ifa_next = i + 1 == count ? nullptr : &entries[i+1];
        }
        entries[3].ifa_flags |= IFF_LOOPBACK;
        entries[4].ifa_flags = 0;
        entries[5].ifa_flags |= IFF_BROADCAST;
        entries[5].ifa_broadaddr = entries[5].ifa_addr;
        addresses[8].sin_family = AF_INET6;
        entries[9].ifa_addr = nullptr;
        return list_addresses(entries);
    };
    auto matches = [](HWND edit, const char* value) {
        char text[128]{};
        GetWindowTextA(edit, text, sizeof(text));
        return !std::strcmp(text, value);
    };
    const char* here = "127.82.99.1";
    const char* others = "127.82.99.2,127.82.99.3";
    auto saved = [&]() {
        const Addresses current;
        const auto* a = SDL_getenv(local_env);
        const auto* b = SDL_getenv(peers_env);
        return current.here == here && current.others == others && a && b &&
               !std::strcmp(a, here) && !std::strcmp(b, others);
    };
    auto press = [](SDL_Scancode key) {
        if (!events::push_key(key)) return false;
        Windows_Message_Handler();
        return true;
    };
    auto type = [](HWND edit, const char* text) {
        SetFocus(edit);
        SDL_Event event{};
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.text = text;
        if (!SDL_PushEvent(&event)) return false;
        Windows_Message_Handler();
        char input[128]{};
        GetWindowTextA(edit, input, sizeof(input));
        return !std::strcmp(input, text);
    };
#define CHECK_ADDRESS(expr) do { if (!(expr)) { \
        std::fprintf(stderr, "ra2: LAN addresses %d: %s\n", __LINE__, #expr); return false; \
    } } while (0)
    CHECK_ADDRESS(automatic.apply());
    {
        Dialog d(reader);
        CHECK_ADDRESS(d.open() && !d.manual());
        auto a = GetDlgItem(d.handle, local), b = GetDlgItem(d.handle, peers);
        auto box = GetDlgItem(d.handle, adapter);
        CHECK_ADDRESS(!IsWindowVisible(a) && !IsWindowVisible(b) && !IsWindowVisible(box) && !reads);
        CHECK_ADDRESS(press(SDL_SCANCODE_DOWN) && d.manual() && IsWindowVisible(a) && IsWindowVisible(b));
        CHECK_ADDRESS(IsWindowVisible(box) && !reads && !GetWindowTextLengthA(a));
        CHECK_ADDRESS(press(SDL_SCANCODE_TAB) && GetFocus() == a);
        CHECK_ADDRESS(type(a, "127.82.99.255"));
        SendDlgItemMessageA(d.handle, IDOK, BM_CLICK, 0, 0);
        CHECK_ADDRESS(!d.result && GetFocus() == a && GetWindowTextLengthA(GetDlgItem(d.handle, status)));
        CHECK_ADDRESS(type(a, here));
        CHECK_ADDRESS(press(SDL_SCANCODE_TAB) && GetFocus() == b);
        for (auto invalid : {"", "127.82.99.0", "127.82.99.1", "127.82.99.2,127.82.99.2",
                            "127.82.99.2, 127.82.99.3", "127.82.99.2,"}) {
            SetWindowTextA(b, invalid);
            SendDlgItemMessageA(d.handle, IDOK, BM_CLICK, 0, 0);
            CHECK_ADDRESS(!d.result && GetFocus() == b && !Addresses{}.manual());
        }
        CHECK_ADDRESS(type(b, others));
        CHECK_ADDRESS(press(SDL_SCANCODE_TAB) && GetFocus() == box && !reads);
        CHECK_ADDRESS(press(SDL_SCANCODE_F4) && reads == 1 && d.choices.size() == 2);
        CHECK_ADDRESS(d.choices[0].ip == first && d.choices[1].ip == second &&
                      d.choices[0].label.find("test0") != std::string::npos);
        CHECK_ADDRESS(press(SDL_SCANCODE_END) && matches(a, here) && press(SDL_SCANCODE_ESCAPE));
        CHECK_ADDRESS(!d.result && d.choices.empty() && matches(a, here) && matches(b, others));
        empty = true;
        CHECK_ADDRESS(press(SDL_SCANCODE_F4) && reads == 2 && d.choices.empty());
        CHECK_ADDRESS(press(SDL_SCANCODE_RETURN) && !d.result && matches(a, here));
        empty = false;
        auto apply = GetDlgItem(d.handle, IDOK);
        POINT pt{40,16};
        CHECK_ADDRESS(ClientToScreen(apply, &pt) && ScreenToClient(MainWindow, &pt) && events::push_click(pt));
        Windows_Message_Handler();
        CHECK_ADDRESS(d.result == Result::applied && saved());
    }
    {
        Dialog d(reader);
        CHECK_ADDRESS(d.open() && d.manual());
        char text[128]{};
        GetDlgItemTextA(d.handle, peers, text, sizeof(text));
        CHECK_ADDRESS(!std::strcmp(text, others) && reads == 2);
        auto box = GetDlgItem(d.handle, adapter);
        auto click = [&](POINT pt) {
            if (!ClientToScreen(box, &pt) || !ScreenToClient(MainWindow, &pt) || !events::push_click(pt))
                return false;
            Windows_Message_Handler();
            return true;
        };
        CHECK_ADDRESS(click({40, 12}) && reads == 3 && GetCapture() == box);
        CHECK_ADDRESS(click({40, 27 + 20 + 10}) && d.choices.empty());
        auto a = GetDlgItem(d.handle, local);
        CHECK_ADDRESS(matches(a, first) && matches(GetDlgItem(d.handle, peers), others) && saved());
        SetFocus(box);
        CHECK_ADDRESS(press(SDL_SCANCODE_F4) && reads == 4 && press(SDL_SCANCODE_END));
        CHECK_ADDRESS(press(SDL_SCANCODE_RETURN) && matches(a, second) && saved());
        // The existing validator still rejects mixed LAN and loopback peers.
        SendDlgItemMessageA(d.handle, IDOK, BM_CLICK, 0, 0);
        CHECK_ADDRESS(!d.result && GetFocus() == GetDlgItem(d.handle, peers) && saved());
        SetDlgItemTextA(d.handle, peers, "127.82.99.4");
        CHECK_ADDRESS(press(SDL_SCANCODE_ESCAPE) && d.result == Result::back && saved());
    }
    {
        Dialog d(reader);
        CHECK_ADDRESS(d.open() && d.manual() && press(SDL_SCANCODE_UP) && !d.manual());
        CHECK_ADDRESS(!IsWindowVisible(GetDlgItem(d.handle, local)) &&
                      !IsWindowVisible(GetDlgItem(d.handle, adapter)) && reads == 4);
        CHECK_ADDRESS(press(SDL_SCANCODE_TAB) && GetFocus() == GetDlgItem(d.handle, IDOK));
        CHECK_ADDRESS(press(SDL_SCANCODE_RETURN));
        CHECK_ADDRESS(d.result == Result::applied && !Addresses{}.manual() &&
                      !SDL_getenv(local_env) && !SDL_getenv(peers_env));
    }
#undef CHECK_ADDRESS
    return true;
}
} // namespace ra2::game
