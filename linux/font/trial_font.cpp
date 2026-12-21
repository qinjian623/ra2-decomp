// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_font.h"
#include "always.h"
#include "bitfont.h"
#include "../native/pixels.h"
#include <array>
#include <memory>
#include <vector>

namespace ra2::trial {
namespace {
constexpr int height = 14, stride = 2, bytes = 1 + height * stride;

int draw(unsigned code, unsigned char* rows)
{
#ifdef RA2_MENU_CHINESE
    return i18n::game_glyph(code, rows);
#else
    if (code < 32 || code > 126) return 0;
    // The small font uses the same spacing as the sidebar. Leave one
    // blank column so adjacent letters do not touch.
    const auto* shape = pixels::glyph(char(code));
    if (code != ' ' && shape == pixels::glyph(' ')) shape = pixels::glyph('?');
    for (int y = 0; y < 7; ++y) rows[(y + 3) * stride] = shape[y] << 3;
    return 6;
#endif
}
}

bool install_font(BitFont& font)
{
    // BitFont indexes characters by a one-based UTF-16 table. Strings in
    // the mission timer, messages and sidebar all use this same instance.
    auto table = std::make_unique<unsigned short[]>(65536);
    std::vector<unsigned char> bitmaps;
    for (unsigned code = 32; code < 65536; ++code) {
        std::array<unsigned char, bytes> bitmap{};
        int width = draw(code, bitmap.data() + 1);
        if (!width) continue;
        if (width < 0 || width > stride * 8) return false;
        bitmap[0] = width;
        bitmaps.insert(bitmaps.end(), bitmap.begin(), bitmap.end());
        table[code] = static_cast<unsigned short>(bitmaps.size() / bytes);
    }
    if (!table['0'] || !table[':'] || !table['X'] || (i18n::chinese() && !table[u'电'])) return false;
    auto data = std::make_unique<char[]>(bitmaps.size());
    std::memcpy(data.get(), bitmaps.data(), bitmaps.size());
    auto* fresh = new BitFont::InternalData();
    fresh->FontWidth = height;
    fresh->Stride = stride;
    fresh->FontHeight = height;
    fresh->Lines = height + 2;
    fresh->Count = fresh->ValidSymbolCount = int(bitmaps.size() / bytes);
    fresh->SymbolDataSize = bytes;
    fresh->SymbolTable = table.release();
    fresh->Bitmaps = data.release();
    if (font.InternalPTR) font.InternalPTR->Destroy();
    font.InternalPTR = fresh;
    font.field_18 = fresh->Stride;
    font.field_1C = fresh->Lines;
    font.Make_Missing_Char();
    return true;
}
}
