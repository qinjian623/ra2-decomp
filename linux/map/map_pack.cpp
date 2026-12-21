// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_pack.h"
#include "base64.h"
#include "lzo_validate.h"
#include "lzo1x.h"
#include <stdexcept>
#include <string>

namespace ra2 {
namespace {
using Bytes = std::vector<std::uint8_t>;
using View = std::string_view;
} // namespace

Bytes decode_map_section(View text, const std::string& section)
{
    if (text.empty() || text.size() > 64 * 1024 * 1024 || text.size() % 4)
        throw std::invalid_argument("Missing or truncated " + section);
    std::size_t padding = 0;
    if (text.back() == '=')
        padding = text[text.size() - 2] == '=' ? 2 : 1;
    // Base64_Decode ignores invalid characters and stops at the first '='.
    // Validate the entire stream before giving it to the original decoder.
    constexpr View alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const auto body = text.substr(0, text.size() - padding);
    if (body.find_first_not_of(alphabet) != View::npos ||
        (padding && (alphabet.find(body.back()) & (padding == 2 ? 15U : 3U))))
        throw std::invalid_argument("Invalid " + section + " Base64");
    Bytes packed(text.size() / 4 * 3 - padding);
    int n = Base64_Decode(text.data(), static_cast<int>(text.size()), packed.data(),
                          static_cast<int>(packed.size()));
    if (static_cast<std::size_t>(n) != packed.size())
        throw std::invalid_argument("Incomplete " + section + " Base64");
    return packed;
}

MapPack read_map_pack(View encoded, std::size_t total, const char* name)
{
    const std::string section(name);
    MapPack result{decode_map_section(encoded, section), {}};
    const auto& packed = result.packed;
    // LZOPipe emits a little-endian compressed count and plain count per
    // block. Pixels can straddle blocks because 8192 is not a multiple of 3.
    for (std::size_t pos = 0; pos < packed.size();) {
        if (packed.size() - pos < 4)
            throw std::invalid_argument("Truncated " + section + " header");
        unsigned n = packed[pos] + (packed[pos + 1] << 8);
        unsigned plain = packed[pos + 2] + (packed[pos + 3] << 8);
        pos += 4;
        const auto start = result.plain.size();
        if (!n || n > packed.size() - pos || !plain || plain > 8192 || plain > total - start)
            throw std::invalid_argument("Invalid " + section + " block length");
        const auto *block = packed.data() + pos;
        if (lzo_decoded_size(block, n, plain) != plain)
            throw std::invalid_argument("Invalid " + section + " LZO block");
        result.plain.resize(start + plain);
        unsigned written = 0;
        if (lzo1x_decompress(block, n, result.plain.data() + start, &written, nullptr) != LZO_E_OK ||
            written != plain)
            throw std::invalid_argument(section + " decode failed");
        pos += n;
    }
    return result;
}
} // namespace ra2
