// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "units/encounter.h"
using NetworkMatch = ra2::simulation::encounter::Match;

enum class View { none, display, map, movie, terrain, menu, encounter, voxel, image, production, skirmish };
int menu_view(bool self_test);
int production_view(bool self_test, bool opponent = false, bool from_menu = false, const char* map = nullptr);
int battle_view(bool self_test, int stop_key = -1, const NetworkMatch* match = nullptr, const char* map = nullptr);
int engine_check(View view, const char* file, bool self_test, const NetworkMatch* match, const char* palette,
                 bool* selected_installation = nullptr);
