// SPDX-License-Identifier: GPL-3.0-or-later
#include "compat/base64.h"
#include "map_preview.h"
#include <cstdio>
#include <stdexcept>
#include <string>

using Bytes = std::vector<std::uint8_t>;

namespace
{
ra2::MapPreview decode(const std::string &map)
{
    return ra2::read_map_preview({map.begin(), map.end()});
}

void reject(const std::string &map)
{
    try {
        decode(map);
    } catch (const std::invalid_argument &) {
        return;
    }
    throw std::runtime_error("Unexpectedly accepted a malformed map preview");
}

std::string encoded(const Bytes &packed, int width)
{
    std::string base64((packed.size() + 2) / 3 * 4, ' ');
    Base64_Encode(packed.data(), packed.size(), base64.data(), base64.size());
    return "[Preview]\nSize=0,0," + std::to_string(width) + ",1\n[PreviewPack]\n1=" + base64;
}

void examples()
{
    // Produced independently with liblzo2, little-endian block headers and
    // standard Base64. The second sample splits a pixel at the 8192-byte mark.
    auto map = decode("\xef\xbb\xbf[Basic]\r\nName=Demo\r\n[pReView]\r\n"
                      "  sIZE = -1, 4, 2, 2 ; origin is ignored\r\n[PREVIEWPACK]\r\n"
                      "1=EAAMA\r\n2=B3/AAAA/wAAAP////8RAAA=\r\n[Other]\n1=ignored");
    if (map.width != 2 || map.height != 2 ||
        map.rgb != Bytes{255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255})
        throw std::runtime_error("Unexpected preview colours");
    map = decode(
        "[PreviewPack]\n1=PAAAIAJaWlpaWiAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA6hAADFpaWlpaWl\n"
        "2=paWlpaWlpaWhEAAAUAAQASfhEAAA==\n[Preview]\nSize=0,0,2731,1");
    Bytes expected(8192, 0x5a);
    expected.push_back(0x7e);
    if (map.rgb != expected)
        throw std::runtime_error("Pixel across LZO blocks");

    // Three literals, an overlapping copy with one trailing literal and
    // a two-byte match. Both matches refer to the previous output byte.
    const Bytes packed{12, 0, 9, 0, 20, 1, 2, 3, 65, 0, 4, 0, 0, 17, 0, 0};
    if (decode(encoded(packed, 3)).rgb != Bytes{1, 2, 3, 3, 3, 3, 4, 4, 4})
        throw std::runtime_error("Unexpected LZO match output");
    for (std::size_t i = 0; i < packed.size(); ++i) {
        Bytes short_block(packed.begin(), packed.begin() + i);
        if (i >= 4)
            short_block[0] = i - 4;
        reject(encoded(short_block, 3));
    }
}

void malformed()
{
    const std::string pack = "\n[PreviewPack]\n1=EAAMAB3/AAAA/wAAAP////8RAAA=";
    const std::string size = "[Preview]\nSize=0,0,2,2";
    reject("");
    reject(pack);
    reject(size);
    reject(size + "\nSize=0,0,2,2" + pack);
    for (auto value : {"", "2,2", "0,0,2,2,1", "0,0,-1,2", "0,0,0,4", "0,0,4097,1",
                       "0,0,2147483648,1", "0,0,2,3", "0,0,2,1"})
        reject(std::string("[Preview]\nSize=") + value + pack);
    for (auto row : {"1=A", "1=====", "1=AA=Z", "1=AA!Z", "1=EAAMAB3/AAAA/wAAAP////8RAAB=",
                     "2=EAAMAB3/AAAA/wAAAP////8RAAA=", "1=EAAMAB\n1=3/AAAA/wAAAP////8RAAA="})
        reject(size + "\n[PreviewPack]\n" + row);
    for (const auto &bad :
         std::vector<Bytes>{{7, 0, 3, 0, 20, 1, 2, 3, 17, 0},           // truncated payload
                            {7, 0, 0, 0, 20, 1, 2, 3, 17, 0, 0},        // zero output
                            {7, 0, 1, 32, 20, 1, 2, 3, 17, 0, 0},       // block over 8192
                            {8, 0, 3, 0, 21, 1, 2, 3, 4, 17, 0, 0},     // literal overflow
                            {7, 0, 6, 0, 20, 1, 2, 3, 17, 0, 0},        // premature end
                            {7, 0, 3, 0, 20, 1, 2, 3, 17, 1, 0},        // invalid end marker
                            {8, 0, 3, 0, 20, 1, 2, 3, 17, 0, 0, 0},     // trailing input
                            {6, 0, 3, 0, 17, 4, 0, 17, 0, 0},           // no dictionary
                            {9, 0, 6, 0, 20, 1, 2, 3, 76, 0, 17, 0, 0}, // invalid backward distance
                            {9, 0, 3, 0, 20, 1, 2, 3, 64, 0, 17, 0, 0}, // copy overflow
                            {9, 0, 6, 0, 20, 1, 2, 3, 0, 0, 17, 0,
                             0},                      // missing long-distance history
                            {4, 0, 3, 0, 0, 0, 0, 0}, // unterminated length
                            {7, 0, 3, 0, 20, 1, 2, 3, 17, 0, 0, 1, 2, 3}}) // partial next header
    {
        const unsigned plain = bad[2] + (bad[3] << 8);
        reject(encoded(bad, plain ? plain / 3 : 1));
    }
}
} // namespace

int main()
try {
    examples();
    malformed();
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
