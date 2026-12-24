// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
bool installed_menu_available();
int play_installed_menu(bool self_test);
bool has_campaign_save(const char* id);
int play_campaign(const char* id, bool resume, bool self_test);
}
