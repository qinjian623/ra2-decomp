// SPDX-License-Identifier: GPL-3.0-or-later
#include "save_contents.h"
#include <array>
#include "always.h"
#include "cstream.h"
#include "../map/lzo_validate.h"

namespace ra2::storage
{
// Put_All finishes with Speech_Save's closing tag and two 32-bit theme IDs.
// Keep enough block offsets to find the tag even if it straddles blocks.
constexpr unsigned trailer = 12;
struct Position {
    LARGE_INTEGER packed{};
    std::uint64_t plain = 0;
};

bool inspect_contents(IStream* content, SaveContents& result, unsigned minimum_game_bytes)
{
    result = {};
    std::array<Position, trailer> recent{};
    STATSTG stat{};
    if (!content || content->Stat(&stat, STATFLAG_NONAME) != S_OK) return false;
    auto left = stat.cbSize.QuadPart;
    constexpr unsigned limit = CStreamClass::BUFFER_SIZE;
    // Older game builds can write incompressible blocks larger than 64 KiB.
    std::array<unsigned char, limit + limit / 16 + 64 + 3> packed;
    while (left) {
        auto& here = recent[result.blocks % recent.size()];
        here.packed.QuadPart = stat.cbSize.QuadPart - left;
        here.plain = result.bytes;
        std::uint32_t header[2];
        if (left < sizeof(header) || content->Read(header, sizeof(header), nullptr) != S_OK)
            return false;
        left -= sizeof(header);
        const unsigned size = header[0], plain = header[1];
        if (!size || size > left || size > packed.size() || !plain || plain > limit ||
            content->Read(packed.data(), size, nullptr) != S_OK)
            return false;
        left -= size;
        // Original saves may mark even a short final block as a full 64 KiB.
        const auto decoded = ra2::lzo_decoded_size(packed.data(), size, plain);
        if (!decoded || (decoded != plain && (left || plain != limit))) return false;
        result.bytes += decoded;
        ++result.blocks;
    }
    if (!result.blocks || result.bytes < minimum_game_bytes) return false;
    if (minimum_game_bytes) {
        if (result.bytes < trailer) return false;
        const auto end_tag = result.bytes - trailer;
        Position start{};
        for (const auto& block : recent)
            if (block.plain <= end_tag && block.plain > start.plain) start = block;
        // Each block contributes at least one byte. The tag starts in one
        // of the last twelve blocks, at most 64 KiB from its beginning.
        if (end_tag - start.plain >= limit ||
            content->Seek(start.packed, STREAM_SEEK_SET, nullptr) != S_OK) return false;
        CStreamClass probe;
        std::uint32_t tag;
        if (probe.Link_Stream(content) != S_OK ||
            probe.Read(packed.data(), end_tag - start.plain, nullptr) != S_OK ||
            probe.Read(&tag, sizeof(tag), nullptr) != S_OK || tag != 0x566f7845)
            return false;
    }
    return content->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK;
}
}
