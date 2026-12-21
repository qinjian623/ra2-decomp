// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>

namespace ra2::game {
// The menu and results use zero for an unassigned player. The engine's
// team_at() returns -1 for that seat, so convert it before selecting a label.
struct TeamLabel { const char* number; const char* name; };
inline constexpr std::array<TeamLabel, 5> team_labels{{
    {"-", "INDEPENDENT"}, {"1", "TEAM 1"}, {"2", "TEAM 2"}, {"3", "TEAM 3"}, {"4", "TEAM 4"}
}};

inline constexpr TeamLabel team_label(int choice)
{
    return choice >= 0 && choice < int(team_labels.size()) ? team_labels[choice] : TeamLabel{"?", "?"};
}
} // namespace ra2::game
