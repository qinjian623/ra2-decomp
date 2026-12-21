// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2
{
// An independent LZO1X block, up to 128 KiB packed and 64 KiB unpacked.
// Returns zero for invalid, empty or over-limit blocks.
unsigned lzo_decoded_size(const unsigned char *src, unsigned size, unsigned limit) noexcept;
}
