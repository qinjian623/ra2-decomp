// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ccfile.h"
#include "ccini.h"
#include "csf.h"
#include "ra2_wide.h"
#include "stringtable.h"
#include <charconv>
#include <cstring>

namespace ra2::missions {
// The installed expansion index takes priority even when a specific
// mission is missing from it. Never mix chapters from two editions.
inline bool index(CCFileClass& file, const char* primary = "MISSIONMD.INI")
{
    file.Set_Name(primary);
    if (!file.Is_Available(0)) file.Set_Name("MISSION.INI");
    return file.Is_Available(0);
}

// Put_UnicodeString writes comma-separated UTF-16 code units, normally
// with a final comma. A plain name such as "Cafe" must remain literal.
inline bool read_name(const CCINIClass& ini, const char* path, wchar_t (&wide)[1024])
{
    char name[1024]{};
    const int length = ini.Get_String(path, "Name", "", name, sizeof(name));
    if (length <= 0 || length == int(sizeof(name)) - 1) return false;
    if (std::strchr(name, ',') && !name[std::strspn(name, "0123456789ABCDEFabcdef, \t")]) {
        const char* p = name;
        const char* end = name + length;
        auto* out = wide;
        while (p < end) {
            p += std::strspn(p, " \t");
            unsigned short code = 0;
            const auto part = std::from_chars(p, end, code, 16);
            if (part.ec != std::errc{} || !code) return false;
            *out++ = wchar_t(code);
            p = part.ptr + std::strspn(part.ptr, " \t");
            if (p < end && *p++ != ',') return false;
        }
        *out = 0;
    } else if (!ra2_mb_to_wide(name, -1, wide, 1024)) return false;
    return *wide != 0;
}

template<std::size_t N>
inline void copy_title(wchar_t (&out)[N], const wchar_t* text)
{
    ra2_wcsncpy(out, text, N);
    out[N - 1] = 0;
    if (N > 1 && out[N - 2] >= 0xd800 && out[N - 2] <= 0xdbff) out[N - 2] = 0;
}

// Missing labels are optional here. LoadString would manufacture a
// diagnostic string and overwrite the mission's own Name.
template<std::size_t N>
inline const wchar_t* label(const CCINIClass& ini, const char* path, const char* field, char (&key)[N])
{
    key[0] = 0;
    char value[sizeof(CSFLabel::Name) + 1]{};
    const int length = ini.Get_String(path, field, "", value, sizeof(value));
    if (length <= 0 || length >= int(sizeof(CSFLabel::Name)) || length >= int(N)) return nullptr;
    const auto* text = StringTable::FindString(value);
    if (!text || !*text || !ra2_wcscmp(text, L"No Name")) return nullptr;
    std::memcpy(key, value, length + 1);
    return text;
}

template<std::size_t N>
inline const wchar_t* briefing(const CCINIClass& ini, const char* path, char (&key)[N])
{
    if (auto* text = label(ini, path, "Briefing", key)) return text;
    return label(ini, path, "LSLoadBriefing", key);
}
} // namespace ra2::missions
