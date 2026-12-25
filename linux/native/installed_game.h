// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
#ifdef __APPLE__
// Applied only to a hidden campaign self-test, never to saved preferences.
struct CampaignTest {
    unsigned frames = 120;
    int width = 0, height = 0;
};
inline CampaignTest campaign_test;
#endif
bool installed_menu_available();
int play_installed_menu(bool self_test, int (*probe)(int) = nullptr, int players = 0);
bool has_campaign_save(const char* id);
int play_campaign(const char* id, bool resume, bool self_test, const char* test_slot = nullptr);
}
