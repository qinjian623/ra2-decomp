// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_names.h"
#include "../net/lan_text.h"
#include <cstddef>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "session.h"

namespace ra2::game {
bool valid_player_name(const std::string& name)
{
    if (name.empty() || name.size() > max_player_name_bytes || name.front() == ' ' || name.back() == ' ')
        return false;
    if (!net::visible_lan_text(name) || name.find_first_of(":,[]") != std::string::npos) return false;
    // Reserve chat sender and team separators, including their CJK forms.
    for (auto* separator : {"：", "，", "［", "］", "【", "】"})
        if (name.find(separator) != std::string::npos) return false;
    return true;
}

namespace {
// No new command or extra bytes on the wire. A zero-filled legacy packet
// lacks the tag. Neither transport uses the engine's Name for display names.
constexpr char tag[] = {'N', 'i', 'c', 1};
struct NameField {
    char marker[sizeof(tag)];
    unsigned char length;
    char text[max_player_name_bytes];
};
static_assert(sizeof(NameField) == 24);

// Only PlayerInfo (query, ready, go) or GameInfo (answer) is in use.
// Copy the unused tail as bytes, without switching union members.
constexpr auto udp_offset = offsetof(GlobalPacketType, PlayerInfo) + sizeof(GlobalPacketType::PlayerInfo);
static_assert(udp_offset >= offsetof(GlobalPacketType, GameInfo) + sizeof(GlobalPacketType::GameInfo));
static_assert(udp_offset + sizeof(NameField) <= sizeof(GlobalPacketType));
// A trial cable offer uses map/rule IDs and leaves the description empty.
constexpr auto cable_offset = offsetof(SerialPacketType, ScenarioInfo.Scenario);
static_assert(cable_offset + sizeof(NameField) <= offsetof(SerialPacketType, ScenarioInfo.Credits));

void put(char* dest, const std::string& name)
{
    if (!valid_player_name(name)) {
        std::memset(dest, 0, sizeof(NameField));
        return;
    }
    NameField field{};
    std::memcpy(field.marker, tag, sizeof(tag));
    field.length = static_cast<unsigned char>(name.size());
    std::memcpy(field.text, name.data(), name.size());
    std::memcpy(dest, &field, sizeof(field));
}

std::string read(const char* src)
{
    NameField field;
    std::memcpy(&field, src, sizeof(field));
    if (std::memcmp(field.marker, tag, sizeof(tag)) || field.length > sizeof(field.text)) return {};
    std::string name(field.text, field.length);
    if (!valid_player_name(name)) return {};
    return name;
}
} // namespace

void put_lan_name(GlobalPacketType& packet, const std::string& name)
{
    put(reinterpret_cast<char*>(&packet) + udp_offset, name);
}

void put_lan_name(SerialPacketType& packet, const std::string& name)
{
    put(reinterpret_cast<char*>(&packet) + cable_offset, name);
}

std::string read_lan_name(const GlobalPacketType& packet)
{
    return read(reinterpret_cast<const char*>(&packet) + udp_offset);
}

std::string read_lan_name(const SerialPacketType& packet)
{
    return read(reinterpret_cast<const char*>(&packet) + cable_offset);
}
} // namespace ra2::game
