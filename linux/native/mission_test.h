// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

enum class MissionMode { bootstrap, reject, compare, resume, menu_save, play, exercise, engine_menu };

int run_mission_test(MissionMode mode, bool campaign = false);
bool exercise_briefing();
bool exercise_paused_menu(bool exit);
bool exercise_mission_menu(bool manage_files);
int play_test_mission(bool self_test, bool campaign = false);
int inspect_skirmish_map(const char* name, bool mission, bool shared_tiles, const char* game_dir);
int play_skirmish_trial(bool self_test, bool field);
int play_factory_trial(bool self_test);
int play_base_battle(bool self_test, bool field);
int play_lan_trial(bool host, unsigned port, bool self_test, bool field, bool bases);
