// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <charconv>
#include <string>
#include <string_view>

namespace ra2::game {
// A trial uses COM1..4 for a direct cable and 1024..65535 for UDP.
// Only an explicit COM name selects a device. Bare low numbers are invalid.
inline bool serial_port(unsigned port) { return port >= 1 && port <= 4; }

inline unsigned parse_port(std::string_view text, bool allow_serial)
{
    if (allow_serial && text.size() == 4 && (text.substr(0, 3) == "COM" || text.substr(0, 3) == "com") &&
        text[3] >= '1' && text[3] <= '4') return text[3] - '0';
    if (text.empty() || text.size() > 5) return 0;
    unsigned n = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, n);
    return result.ec == std::errc() && result.ptr == end && n >= 1024 && n <= 65535 ? n : 0;
}

inline std::string port_name(unsigned port)
{
    return (serial_port(port) ? "COM" : "") + std::to_string(port);
}
} // namespace ra2::game
