// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::ipx {
enum class AddressIssue { none, local, peers, limit, duplicate, mixed };

// Parse the same two text fields the IPX transport reads at startup.
// Does not reserve an adapter, open a socket or send any packets.
AddressIssue check_addresses(const char* local, const char* peers);
}
