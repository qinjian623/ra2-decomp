// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#include <initializer_list>
#include <string>
#include "always.h"
#include "ccfile.h"
#include "ccini.h"

namespace ra2::objects {
inline bool valid_stem(const char* stem)
{
    const auto length = std::strlen(stem);
    return length && length <= 24 && std::strspn(stem,
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") == length;
}

// UnitArt follows one RULES Image to an ART section and, if present,
// one more Image to the file. Never follow filenames supplied as paths.
inline std::string image_name(const CCINIClass& ini, const char* key)
{
    char name[80]{};
    if (!key || !valid_stem(key)) return {};
    ini.Get_String(key,"Image",key,name,sizeof(name));
    return valid_stem(name) ? name : "";
}

inline bool read_ini(CCINIClass& ini, const char* expansion, const char* base)
{
    for (auto* name : {expansion,base}) {
        CCFileClass file(name);
        if (file.Is_Available() && file.Size() > 0 && file.Size() <= 8*1024*1024)
            return ini.Load(file,false,false) != 0;
    }
    return false;
}
} // namespace ra2::objects
