// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

class CCINIClass;

namespace ra2::game {
// A local profile selects graphics only. Never put it into a map or a save.
enum class ArtProfileResult { saved, invalid, unavailable };
struct ArtRole;
void current_art_choices(CCINIClass& choices);
ArtProfileResult save_art_choices(CCINIClass& choices);
std::string art_choice(const CCINIClass& choices, const ArtRole& role);
bool set_art_choice(CCINIClass& choices, const ArtRole& role, const std::string& type);
ArtProfileResult set_art_profile(const std::string& file);
bool has_art_profile();
bool load_art_profile(CCINIClass& choices, const std::string& folder);
bool import_art_profile(CCINIClass& choices, const std::string& file);

// Called while local game archives are mounted. The trial never loads these
// files as game rules. Only the selected image names survive this call.
void resolve_unit_art(CCINIClass& choices, CCINIClass& art);
}
