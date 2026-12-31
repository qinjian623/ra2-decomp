// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include "always.h"
#include "_theater.h"
#include "art_names.h"
#include "../../codec/sprite_rle.h"
#include "convert.h"
#include "msanim.h"

void Theater_Name_Fixup(char* name, TheaterType theater);
void Generic_Theater_Name(char* name);

namespace ra2::objects {
inline bool read_palette(PaletteClass& palette, const std::string& name)
{
    CCFileClass file(name.c_str());
    unsigned char colors[768];
    if (!file.Is_Available() || file.Size() != sizeof(colors) ||
        file.Read(colors,sizeof(colors)) != sizeof(colors)) return false;
    for (int i=0; i<256; ++i) {
        auto* c = colors + i*3;
        if ((c[0] | c[1] | c[2]) > 63) return false;
        palette[i] = RGBClass(c[0] << 2,c[1] << 2,c[2] << 2);
    }
    return true;
}

inline std::unique_ptr<ConvertClass> drawer(Surface& target, const std::string& name, PaletteClass* copy = nullptr)
{
    PaletteClass palette;
    if (!read_palette(palette,name)) return {};
    if (copy) *copy = palette;
    return std::make_unique<ConvertClass>(palette,palette,target);
}

// SHPStruct::Get_Data trusts the file offsets. The original RLE blitters
// likewise walk rows without an end pointer. Check the requested frame once.
struct Sprite {
    std::vector<unsigned char> data;
    std::vector<signed char> checked;
    const SHPStruct* shape() const { return reinterpret_cast<const SHPStruct*>(data.data()); }

    bool read(const char* name)
    {
        static_assert(sizeof(SHPStruct) == 8 && sizeof(SHPFrame) == 24);
        CCFileClass file(name);
        int size = file.Is_Available() ? file.Size() : 0;
        if (size < int(sizeof(SHPStruct)) || size > 32*1024*1024) return false;
        data.resize(size);
        if (file.Read(data.data(),size) != size) return false;
        auto& header = *shape();
        if (header.Flags || header.Width <= 0 || header.Height <= 0 || header.Count <= 0 ||
            sizeof(SHPStruct) + header.Count * sizeof(SHPFrame) > data.size()) return false;
        checked.assign(header.Count, 0);
        return true;
    }

    bool check(int index)
    {
        const auto& h = *shape();
        const auto& frame = reinterpret_cast<const SHPFrame*>(data.data()+sizeof(SHPStruct))[index];
        if (frame.Left < 0 || frame.Top < 0 || frame.Width <= 0 || frame.Height <= 0 ||
            frame.Left + frame.Width > h.Width || frame.Top + frame.Height > h.Height ||
            frame.Offset < int(sizeof(SHPStruct) + h.Count * sizeof(SHPFrame)) ||
            frame.Offset >= int(data.size())) return false;
        std::size_t p = frame.Offset;
        if (!(frame.Flags & 2)) return p + frame.Width * frame.Height <= data.size();
        for (int y=0; y<frame.Height; ++y) {
            if (p+2 > data.size()) return false;
            std::size_t end = p + data[p] + 256 * data[p+1];
            p += 2;
            if (end <= p || end > data.size()) return false;
            if (!normalize_shp_row(data.data()+p,end-p,frame.Width)) return false;
            p = end;
        }
        return true;
    }

    bool frame(int index)
    {
        if (index < 0 || index >= int(checked.size())) return false;
        if (!checked[index]) checked[index] = check(index) ? 1 : -1;
        return checked[index] == 1;
    }

    // An empty mask is a valid absence of shadow. Never give that frame to
    // the blitter, or accept the same placeholder for a visible body.
    bool drawable(int index, bool paired, bool* draw_shadow = nullptr)
    {
        if (!frame(index)) return false;
        bool draw = false;
        if (paired) {
            const auto& h = *shape();
            if ((h.Count & 1) || index >= h.Count/2) return false;
            const int mask = index + h.Count/2;
            const auto& f = reinterpret_cast<const SHPFrame*>(data.data()+sizeof(SHPStruct))[mask];
            if (!f.Width && !f.Height && !f.Offset) {
                if (f.Left < 0 || f.Top < 0 || f.Left > h.Width || f.Top > h.Height) return false;
            } else {
                if (!frame(mask)) return false;
                draw = true;
            }
        }
        if (draw_shadow) *draw_shadow = draw;
        return true;
    }

    bool load(const char* stem, TheaterType theater, bool suffix, bool replace_letter,
              std::string* filename = nullptr)
    {
        if (!valid_stem(stem)) return false;
        char name[32];
        std::snprintf(name,sizeof(name),"%s.%s",stem,suffix ? Theaters[theater].Suffix : "SHP");
        if (replace_letter) Theater_Name_Fixup(name,theater);
        if (!read(name)) {
            if (!replace_letter || std::strlen(stem) < 2) return false;
            Generic_Theater_Name(name);
            if (!read(name)) return false;
        }
        if (filename) *filename = name;
        return true;
    }
};
} // namespace ra2::objects
