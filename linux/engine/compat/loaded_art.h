// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::files {
// FileSystem lends cached shapes. Only a successful raw file read owns char[].
template<class T> void release_art(T*& data, bool& owned)
{
    if (owned) delete[] reinterpret_cast<const char*>(data);
    data = nullptr;
    owned = false;
}
}
