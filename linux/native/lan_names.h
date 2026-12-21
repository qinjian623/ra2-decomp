// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>

struct GlobalPacketType;
struct SerialPacketType;

namespace ra2::game {
inline constexpr unsigned max_player_name_bytes = 19;
bool valid_player_name(const std::string& name);

// Use only on trial lobby announcements / replies, never in the simulation.
// An empty value on either side keeps the original seat label.
void put_lan_name(GlobalPacketType& packet, const std::string& name);
void put_lan_name(SerialPacketType& packet, const std::string& name);
std::string read_lan_name(const GlobalPacketType& packet);
std::string read_lan_name(const SerialPacketType& packet);
} // namespace ra2::game
