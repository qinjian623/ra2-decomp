// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

struct GlobalPacketType;
class IPXAddressClass;

namespace ra2::game {
// Request public rules before generating the trial map or taking a seat.
int request_lan_rules(unsigned port);
// Return a requested seat number only after successfully sending the rules.
unsigned answer_lan_rules(const GlobalPacketType& message, IPXAddressClass& peer, unsigned taken = 0);
}
