// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_names.h"
#include <cstdio>
#include <string_view>
#include "always.h"
#include "globals.h"
#include "session.h"

namespace {
using namespace ra2::game;
template<class Packet> bool round_trip(Packet& packet)
{
    // Older peers do not use the display-name field.
    if (!read_lan_name(packet).empty()) return false;
    const std::string name = "桥𠀀北青石站";
    if (name.size() != max_player_name_bytes) return false;
    put_lan_name(packet, name);
    if (read_lan_name(packet) != name) return false;
    auto data = reinterpret_cast<char*>(&packet);
    const auto start = std::string_view(data, sizeof(packet)).find(name);
    if (start == std::string_view::npos || start < 2) return false;
    // The receiver ignores damaged or unsupported names and keeps its
    // original seat labels. Neighbouring game fields stay valid.
    data[start-1] = char(name.size() + 1);
    if (!read_lan_name(packet).empty()) return false;
    data[start-1] = char(name.size());
    data[start-2] ^= 1;
    if (!read_lan_name(packet).empty()) return false;
    data[start-2] ^= 1;
    data[start] = ':';
    if (!read_lan_name(packet).empty()) return false;
    put_lan_name(packet, "-Player 2");
    if (read_lan_name(packet) != "-Player 2") return false;
    put_lan_name(packet, "");
    return read_lan_name(packet).empty();
}
} // namespace

int test_lan_names()
{
    using namespace ra2::game;
    for (const char* bad : {"", " ", " X", "X ", "桥𠀀北青石站1", "队:长", "a：b", "[1]", "［Team］",
                            "【A】", "X,Y", "X，Y", "换\n行", "\t", "A\u200bB", "C\u202e", "D\ufe0f",
                            "X\xff", "\xe4\xb8", "A\xf0\xa0\x80"})
        if (valid_player_name(bad)) return 1;
    if (valid_player_name(std::string("a\0b", 3)) || !valid_player_name("桥𠀀 & 42") ||
        !valid_player_name("1234567890123456789")) return 1;
    GlobalPacketType udp{};
    udp.Command = NET_QUERY_GAME;
    udp.PlayerInfo.BuildNumber = 325;
    udp.PlayerInfo.Flag = 0x5858;
    if (!round_trip(udp) || udp.PlayerInfo.Flag != 0x5858 || udp.PlayerInfo.BuildNumber != 325) return 1;
    GlobalPacketType reply{};
    reply.Command = NET_ANSWER_GAME;
    reply.GameInfo.IsOpen = true;
    if (!round_trip(reply) || !reply.GameInfo.IsOpen) return 1;
    SerialPacketType cable{};
    cable.Command = SERIAL_GAME_OPTIONS;
    cable.ScenarioInfo.Credits = 7300;
    cable.ScenarioInfo.MaxVersion = 18;
    if (!round_trip(cable) || cable.ScenarioInfo.Credits != 7300 || cable.ScenarioInfo.MaxVersion != 18) return 1;
    std::puts("ra2: LAN UTF-8 names, UDP queries, replies and cable offers OK");
    return 0;
}
