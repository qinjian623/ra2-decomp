// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Included by menu.cpp only in test builds. Run through the interactive
// menu, including its address, base setup and parent-window return paths.
struct NetworkMenuTest {
    enum Stage { main, choose, cancel_setup, launch, returned, quit } stage = main;
    const char* port = nullptr;
    bool bases = false, group = false, strait = false, river = false;
    int seat = 0;

    bool begin()
    {
        const char* game = std::getenv("RA2_TEST_NETWORK_MENU");
        if (!game) return false;
        group = !std::strcmp(game, "group");
        strait = !std::strcmp(game, "strait");
        river = !std::strcmp(game, "river");
        bases = group || strait || river || !std::strcmp(game, "bases");
        if (!bases && std::strcmp(game, "scouts")) return false;
        if (const char* guest = std::getenv("RA2_TEST_NETWORK_GUEST"))
            seat = group && !std::strcmp(guest, "2") ? 2 : 1;
        auto* number = std::getenv("RA2_TEST_NETWORK_PORT");
        if (!number || !*number) return false;
        port = number;
        return true;
    }

    bool input(const Dialog& dialog, const NetworkDialog& network, const std::string& status, int& button)
    {
        if (stage == main || stage == quit) {
            button = stage == main ? 1400 : 1006;
            return dialog.page == Page::main;
        }
        if (dialog.page != Page::network || !status.empty()) return false;
        auto w = dialog.handle;
        constexpr int mode = 17189, role = 1492, number = 1489, fields = 17190, file = 17191, players = 17193;
        auto down = [&](int id) {
            SetFocus(GetDlgItem(w, id));
            if (!push_key(SDL_SCANCODE_DOWN)) return false;
            Windows_Message_Handler();
            return true;
        };
        const bool external = bases && !strait && !river;
        if (stage == choose) {
            if ((!bases && !down(mode)) || (group && !down(players)) || (external && !down(fields)))
                return false;
            if (river) {
                SetFocus(GetDlgItem(w, fields));
                if (!push_key(SDL_SCANCODE_END)) return false;
                Windows_Message_Handler();
            }
            if (!bases && seat == 1)
                SendDlgItemMessageA(w, 17195, BM_CLICK, 0, 0);
            for (int i = 0; i < seat; ++i)
                if (!down(role)) return false;
            SetFocus(GetDlgItem(w, number));
            SendDlgItemMessageA(w, number, EM_SETSEL, 0, -1);
            SDL_Event event{};
            event.type = SDL_EVENT_TEXT_INPUT;
            event.text.text = port;
            if (!SDL_PushEvent(&event)) return false;
            Windows_Message_Handler();
        }
        if (!bases && seat == 1 &&
            SendDlgItemMessageA(w, 17195, BM_GETCHECK, 0, 0) != BST_CHECKED) return false;
        char value[32]{}, path[128]{};
        GetDlgItemTextA(w, number, value, sizeof(value));
        GetDlgItemTextA(w, file, path, sizeof(path));
        if (group && (SendDlgItemMessageA(w, players, CB_GETCURSEL, 0, 0) != 1 ||
                      !IsWindowEnabled(GetDlgItem(w, fields)))) return false;
        if (strait && (!network.field.empty() ||
            std::strcmp(path, stage == returned ? "Built-in strait" : "Built-in battlefield"))) return false;
        const int expected = river ? SendDlgItemMessageA(w, fields, LB_GETCOUNT, 0, 0) - 1 : int(external);
        if (river && (expected <= 0 || !network.field.empty() || std::strcmp(path, "Alder Crossing"))) return false;
        if (std::strcmp(value, port) || !*path || (external && std::strcmp(path, "High ground.yrm")) ||
            network.mode != (bases ? NetworkDialog::Mode::bases : NetworkDialog::Mode::scouts) ||
            SendDlgItemMessageA(w, role, CB_GETCURSEL, 0, 0) != seat ||
            SendDlgItemMessageA(w, fields, LB_GETCURSEL, 0, 0) != expected) return false;
        button = stage == choose ? NetworkDialog::address_button : stage == returned ? IDCANCEL : IDOK;
        return true;
    }

    bool next(int result)
    {
        switch (stage) {
        case main: stage = choose; return result == 3;
        case choose:
            stage = bases ? cancel_setup : launch;
            return result == NetworkDialog::addresses && push_key(SDL_SCANCODE_ESCAPE);
        case cancel_setup:
            stage = launch;
            // Cancel a pending strait on both peers. It must still be unchecked
            // on re-entry, or the next click would start an ordinary land battle.
            if (strait && !push_click(SDL_Point{716,117})) return false;
            return result == NetworkDialog::start && push_key(SDL_SCANCODE_ESCAPE);
        case launch:
            stage = returned;
            if (strait && !push_click(SDL_Point{716,117})) return false;
            if (bases && seat == 1 && !push_click(SDL_Point{353,371})) return false;
            // Select start 4 for green. Everyone uses the same rules but chooses their own panel.
            if (group) return result == NetworkDialog::start && push_click(SDL_Point{300,457}) &&
                              push_key(SDL_SCANCODE_END) && push_key(SDL_SCANCODE_RETURN) &&
                              push_click(SDL_Point{54,490}) && push_click(SDL_Point{210,490}) &&
                              push_click(SDL_Point{494,490}) &&
                              (seat != 1 || push_click(SDL_Point{360,490})) && push_click(SDL_Point{718,216});
            return result == NetworkDialog::start && (!bases || push_click(SDL_Point{718,216}));
        case returned: stage = quit; return result == back;
        case quit:
            if (result != leave) return false;
            std::puts("ra2: returned to LAN with map, role and port retained");
            return true;
        }
        return false;
    }
} network_test;
