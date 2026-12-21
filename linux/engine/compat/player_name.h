// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ra2_wide.h"

namespace ra2::player {
// Session.Handle and the LAN packet contain bytes, not UTF-16 units.
// The bounded converter stops before a scalar that would split across
// the end of the buffer. Reserve a byte even on an exact fit.
template<std::size_t N>
inline void copy(char (&out)[N], const wchar_t* text)
{
    const auto n = ra2_wcstombs(out, text, N - 1);
    out[n < N ? n : 0] = 0;
}

// Some engine callbacks take a mutable pointer to a temporary name.
char* bytes(const wchar_t* text);
} // namespace ra2::player
