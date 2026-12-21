// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
using lzo_byte = unsigned char;
using lzo_uint = unsigned int;
using lzo_voidp = void *;
constexpr int LZO_E_OK = 0;
constexpr int LZO_E_ERROR = -1;
int lzo1x_decompress(const lzo_byte *in, lzo_uint in_len, lzo_byte *out, lzo_uint *out_len,
                     lzo_voidp work);
