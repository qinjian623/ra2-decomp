// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <string>
#include <vector>
#include <windows.h>

namespace ra2::game {
// In-game text is local UI. The engine's ordinary Message_Input and
// Session.Messages handle sending, receiving, ordering and expiration.
class LanChat {
    HWND entry = nullptr, prompt = nullptr;
    std::array<HWND, 8> rows{};
    std::array<std::string, 8> display_names{};
    std::vector<std::string> shown;
    bool allies_only = false;
    int editing_beacon = -1;
    struct Caption {
        HWND window = nullptr;
        int x = 0, y = 0, width = 0;
        std::string text;
    };
    Caption captions[8][3];
    void refresh_beacons();
    void begin(bool allies);
    void finish(bool send);
    void refresh();
public:
    static const char* hint();
    static const char* beacon_hint();
    explicit LanChat(const std::array<std::string, 8>* names = nullptr);
    ~LanChat();
    LanChat(const LanChat&) = delete;
    LanChat& operator=(const LanChat&) = delete;
    bool receive(const MSG& msg);
    bool update(bool testing, bool host);
#ifdef RA2_TEST_CHAT
    bool check_names() const;
    bool exercise(bool host);
private:
    bool received = false, sent = false, team_sent = false, team_checked = false;
    unsigned team_seen = 0;
    bool exercise_beacons(int local);
    int beacon_caption_frame = -1;
    bool exercise_alliances(int local);
    bool alliance_seen = false;
#endif
};
} // namespace ra2::game
