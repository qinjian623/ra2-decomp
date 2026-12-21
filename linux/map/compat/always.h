// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The original Base64 code uses a bit field over a 32-bit word.
static_assert(sizeof(unsigned) == 4, "Base64 packets need 32-bit words");
