// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::game {
enum class ArtKind { building, infantry, vehicle, aircraft, model };
struct ArtRole {
    const char* name;
    const char* label;
    ArtKind kind;
    const char* foundation = "";
    bool icon = true;
};
inline constexpr ArtRole art_roles[] = {
    {"Hub","Command base",ArtKind::building,"2x2"},
    {"Post","Barracks",ArtKind::building,"2x2"},
    {"Works","Vehicle factory",ArtKind::building,"5x3"},
    {"Plant","Ore refinery",ArtKind::building,"3x3"},
    {"Power","Power plant",ArtKind::building,"2x2"},
    {"Watch","Watch tower",ArtKind::building,"2x2"},
    {"Pad","Landing pad",ArtKind::building,"2x2"},
    {"Dock","Shipyard",ArtKind::building,"3x3"},
    {"Revenue","Income station",ArtKind::building,"2x2",false},
    {"Clinic","Field clinic",ArtKind::building,"2x2",false},
    {"Garage","Repair garage",ArtKind::building,"2x2",false},
    {"Walker","Infantry",ArtKind::infantry},
    {"Fixer","Engineer",ArtKind::infantry},
    {"Probe","Scout car",ArtKind::vehicle},
    {"Collector","Ore collector",ArtKind::vehicle},
    {"Constructor","Base vehicle",ArtKind::vehicle},
    {"Launch","Patrol boat",ArtKind::vehicle},
    {"Ferry","Hovercraft",ArtKind::vehicle},
    {"Kite","Helicopter",ArtKind::aircraft},
};
} // namespace ra2::game
