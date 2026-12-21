// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ra2::storage
{
using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;
using Name = std::u16string;
using U32 = std::uint32_t;

// The engine is a 32-bit process. Limit both the allocation tables and the
// aggregate decoded size before trusting any count supplied by a save.
constexpr std::size_t max_file = 128u << 20;
constexpr std::size_t max_data = 120u << 20;
constexpr std::size_t max_streams = 128;
constexpr std::size_t max_properties = 128;
constexpr std::size_t max_property_bytes = 2u << 20;
struct Malformed {};
inline void require(bool ok)
{
    if (!ok) throw Malformed{};
}
struct NameLess {
    bool operator()(const Name& a, const Name& b) const;
};
using Streams = std::map<Name, Bytes, NameLess>;
inline bool same(const Name& a, const Name& b) { return !NameLess{}(a, b) && !NameLess{}(b, a); }
bool valid_name(const Name&);
Bytes encode_compound(const Streams&);
Streams decode_compound(const Bytes&);
// Read a bounded subset of the compound file for the save browser.
Streams read_compound_metadata(int fd, std::size_t size);
bool metadata_stream(const Name& name, U32 size);

// Narrowly scoped binary helpers for previously bounded byte ranges.
inline std::uint16_t u16(const Byte* p) { return p[0] | (p[1] << 8); }
inline U32 u32(const Byte* p) { return u16(p) | (U32(u16(p + 2)) << 16); }
inline void put16(Byte* p, std::uint16_t value)
{
    p[0] = value;
    p[1] = value >> 8;
}
inline void put32(Byte* p, U32 value)
{
    put16(p, value);
    put16(p + 2, value >> 16);
}
} // namespace ra2::storage
