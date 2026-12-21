// SPDX-License-Identifier: GPL-3.0-or-later
// Build this tool for the host. No target-side FreeType or fontconfig is needed.
#include <algorithm>
#include <codecvt>
#include <cstdio>
#include <fstream>
#include <locale>
#include <set>
#include <string>
#include <vector>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SFNT_NAMES_H

namespace {
struct Entry { const char* english; const char* chinese; };
constexpr Entry labels[] = {
#include "chinese.inc"
#include "status.inc"
};

// Retain the system font's own attribution. Require an explicit OFL notice
// from the selected face before embedding any bitmap in the game.
std::string metadata(FT_Face face, int id)
{
    for (unsigned i = 0; i < FT_Get_Sfnt_Name_Count(face); ++i) {
        FT_SfntName entry{};
        if (FT_Get_Sfnt_Name(face, i, &entry) || entry.platform_id != 3 ||
            entry.language_id != 0x409 || entry.name_id != id) continue;
        std::u16string text;
        for (unsigned j = 1; j < entry.string_len; j += 2)
            text.push_back((entry.string[j-1] << 8) | entry.string[j]);
        return std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t>().to_bytes(text);
    }
    return {};
}

bool raster(FT_Face face, int size, const std::set<char32_t>& codes, std::ostream& out,
            const char* name = "mask")
{
    if (FT_Set_Pixel_Sizes(face, 0, size)) return false;
    out << "static const unsigned char " << name << size << "[] =\n";
    constexpr char digits[] = "0123456789abcdef";
    for (auto code : codes) {
        if (!FT_Get_Char_Index(face, code) ||
            FT_Load_Char(face, code, FT_LOAD_RENDER | FT_LOAD_NO_HINTING)) return false;
        const auto& bm = face->glyph->bitmap;
        const int width = std::min(size, std::max(int(bm.width), int(face->glyph->advance.x + 32) / 64));
        const int left = (width - int(bm.width)) / 2;
        const int top = std::clamp((size * 88 + 50) / 100 - face->glyph->bitmap_top,
                                   std::min(0, size-int(bm.rows)), std::max(0, size-int(bm.rows)));
        // Each fixed-size record holds the advance and 4-bit coverage masks.
        std::vector<unsigned char> data(1 + size*size/2);
        data[0] = width;
        for (int y = 0; y < int(bm.rows); ++y) {
            for (int x = 0; x < int(bm.width); ++x) {
                const int row = top+y, col = left+x;
                if (row < 0 || row >= size || col < 0 || col >= width) continue;
                const int offset = row*size + col;
                const auto gray = bm.buffer[y*bm.pitch + x];
                data[1 + offset/2] |= ((gray + 8)/17) << (4*(offset%2));
            }
        }
        out << '"';
        for (auto v : data) out << "\\x" << digits[v >> 4] << digits[v & 15];
        out << "\"\n";
    }
    out << ";\n";
    return bool(out);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 5) return 1;
    FT_Library ft{};
    FT_Face face{};
    if (FT_Init_FreeType(&ft) || FT_New_Face(ft, argv[1], std::stoi(argv[2]), &face)) return 1;
    const auto copyright = metadata(face, 0);
    if (!face->family_name || std::string(face->family_name) != "Noto Sans CJK SC" ||
        copyright.empty() || metadata(face, 13).find("SIL Open Font License, Version 1.1") == std::string::npos)
        return 1;
    std::ifstream terms(argv[3]);
    std::ofstream out(argv[4]);
    if (!terms || !out) return 1;
    out << "static const char notice[] = R\"OFL(Simplified Chinese menu bitmaps, derived from "
        << face->family_name << "\n" << copyright << "\n" << terms.rdbuf() << ")OFL\";\n";
    std::set<char32_t> codes;
    std::set<std::string> keys;
    std::wstring_convert<std::codecvt_utf8<char32_t>, char32_t> utf8;
    for (const auto& label : labels) {
        if (!keys.emplace(label.english).second) {
            std::fprintf(stderr, "Duplicate menu translation: %s\n", label.english);
            return 2;
        }
        for (auto cp : utf8.from_bytes(label.chinese)) codes.insert(cp);
    }
    for (char32_t cp = 32; cp < 127; ++cp) codes.insert(cp);
    out << "static constexpr unsigned codes[] = {";
    for (auto cp : codes) out << unsigned(cp) << ',';
    out << "};\n";
    for (int size : {12, 14, 16, 22, 42})
        if (!raster(face, size, codes, out)) return 1;
    // Save descriptions, command lists and user input are not a fixed
    // vocabulary. Only controls need these additional glyphs at 14 px.
    std::set<char32_t> controls;
    auto add_range = [&](char32_t first, char32_t last) {
        for (auto cp = first; cp <= last; ++cp) {
            if (!codes.count(cp) && FT_Get_Char_Index(face, cp)) controls.insert(cp);
        }
    };
    add_range(0x00a0, 0x024f);
    add_range(0x0400, 0x04ff);
    add_range(0x2000, 0x206f);
    add_range(0x3000, 0x30ff);
    add_range(0x4e00, 0x9fff);
    add_range(0xff01, 0xffef);
    out << "static constexpr unsigned control_codes[] = {";
    for (auto cp : controls) out << unsigned(cp) << ',';
    out << "};\n";
    if (!raster(face, 14, controls, out, "control_mask")) return 1;
    FT_Done_Face(face);
    FT_Done_FreeType(ft);
    std::printf("%zu labels, %zu glyphs, %zu extra control glyphs from %s\n",
                keys.size(), codes.size(), controls.size(), argv[1]);
    out.close();
    return out ? 0 : 1;
}
