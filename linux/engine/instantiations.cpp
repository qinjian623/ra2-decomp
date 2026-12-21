// SPDX-License-Identifier: GPL-3.0-or-later
// Some VC6 objects see only forward declarations and expect another
// translation unit to emit the template and inline debug functions.
#include "always.h"
#include "trect.h"
#include "dbgprint.h"

// IsValid and the four corners are computed properties, never data members.
static_assert(sizeof(TRect<int>) == 4 * sizeof(int), "Clang must preserve __declspec(property)");

template TRect<int> const Intersect<int>(TRect<int> const&, TRect<int> const&, int*, int*);
[[gnu::used]] static auto const debug = &DebugString;
[[gnu::used]] static auto const debug_no_prefix = &DebugStringNoPrefix;
