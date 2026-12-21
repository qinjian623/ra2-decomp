// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_pack.h"
#include "map_preview.h"

#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ra2
{
namespace
{
using Bytes = std::vector<std::uint8_t>;
using View = std::string_view;

View trim(View text)
{
    const auto first = text.find_first_not_of(" \t");
    if (first == View::npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

bool equals(View text, View lowercase)
{
    if (text.size() != lowercase.size())
        return false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if ('A' <= c && c <= 'Z')
            c += 'a' - 'A';
        if (c != lowercase[i])
            return false;
    }
    return true;
}

int number(View text)
{
    text = trim(text);
    if (!text.empty()) {
        int value;
        auto end = text.data() + text.size();
        auto result = std::from_chars(text.data(), end, value);
        if (result.ec == std::errc{} && result.ptr == end)
            return value;
    }
    throw std::invalid_argument("Invalid number in map preview");
}

void dimensions(View text, MapPreview &preview)
{
    // INIClass::Get_Rect stores x,y,width,height. Only the dimensions are
    // used by MapPreviewClass::Read_INI.
    int fields[4];
    for (int i = 0; i < 4; ++i) {
        auto comma = text.find(',');
        if ((i == 3) != (comma == View::npos))
            throw std::invalid_argument("Invalid Preview Size");
        fields[i] = number(text.substr(0, comma));
        if (i != 3)
            text.remove_prefix(comma + 1);
    }
    if (preview.width || fields[2] < 1 || fields[2] > 4096 || fields[3] < 1 || fields[3] > 4096)
        throw std::invalid_argument("Invalid or duplicate Preview dimensions");
    preview.width = fields[2];
    preview.height = fields[3];
}

} // namespace

MapPreview read_map_preview(const Bytes &bytes)
{
    if (bytes.empty() || bytes.size() > 64 * 1024 * 1024)
        throw std::invalid_argument("Invalid map file length");
    View text(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    if (text.substr(0, 3) == "\xef\xbb\xbf")
        text.remove_prefix(3);
    MapPreview preview{};
    std::string encoded;
    enum { Other, Size, Pack } section = Other;
    int line_number = 1;
    while (!text.empty()) {
        auto end = text.find_first_of("\r\n");
        auto line = text.substr(0, end);
        text.remove_prefix(end == View::npos ? text.size() : end + 1);
        line = trim(line.substr(0, line.find(';')));
        if (line.empty())
            continue;
        if (line.front() == '[') {
            section = equals(line, "[preview]")       ? Size
                      : equals(line, "[previewpack]") ? Pack
                                                      : Other;
            continue;
        }
        if (section == Other)
            continue;
        auto eq = line.find('=');
        if (eq == View::npos)
            throw std::invalid_argument("Invalid map preview line");
        auto key = trim(line.substr(0, eq));
        auto value = trim(line.substr(eq + 1));
        if (section == Pack) {
            // INIClass::Put_UUBlock writes 1=, 2=, ... in physical file order.
            if (number(key) != line_number++ || value.empty())
                throw std::invalid_argument("Missing or unordered PreviewPack line");
            encoded.append(value);
        } else if (equals(key, "size")) {
            dimensions(value, preview);
        }
    }
    if (!preview.width)
        throw std::invalid_argument("Map has no Preview Size");
    const auto total = static_cast<std::size_t>(preview.width) * preview.height * 3;
    preview.rgb = read_map_pack(encoded, total, "PreviewPack").plain;
    if (preview.rgb.size() != total)
        throw std::invalid_argument("Incomplete map preview");
    return preview;
}
} // namespace ra2
