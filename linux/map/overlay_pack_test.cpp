// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_pack.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "always.h"
#include "data.h"
#include "lcwpipe.h"
#include "lcwstraw.h"
#include "ramfile.h"
#include "sun.h"
#include "xpipe.h"
#include "xstraw.h"

namespace {
using Bytes = std::vector<std::uint8_t>;
constexpr int block_size = 8192;
static_assert(MAP_CELL_TOTAL == 512 * 512);

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); \
    std::abort(); } } while (false)

// Use the game's writer. In a map save OverlayClass::Write_INI streams each
// cell individually, while other callers pass whole rows or multiple blocks.
Bytes encode(const Bytes& cells, int step)
{
    Bytes packed(cells.size() * 2);
    BufferPipe sink(packed.data(), static_cast<int>(packed.size()));
    LCWPipe pipe(LCWPipe::COMPRESS);
    pipe.Put_To(sink);
    int count = 0;
    for (int i = 0; i < MAP_CELL_TOTAL; i += step)
        count += pipe.Put(cells.data() + i, std::min(step, MAP_CELL_TOTAL - i));
    count += pipe.End();
    CHECK(count > 0 && count < static_cast<int>(packed.size()));
    packed.resize(count);
    return packed;
}

void check_roundtrip(const Bytes& original, int step)
{
    auto packed = encode(original, step);
    Bytes actual;
    CHECK(ra2::decode_overlay_pack(packed, actual) && actual == original);

    // Also exercise the opposite directions of the engine's stream filters.
    BufferStraw source(original.data(), MAP_CELL_TOTAL);
    LCWStraw encoder(LCWStraw::COMPRESS);
    encoder.Get_From(source);
    Bytes output(packed.size() + 1);
    CHECK(encoder.Get(output.data(), static_cast<int>(output.size())) == static_cast<int>(packed.size()));
    output.resize(packed.size());
    CHECK(output == packed);
    Bytes restored(MAP_CELL_TOTAL);
    BufferPipe sink(restored.data(), MAP_CELL_TOTAL);
    LCWPipe reader(LCWPipe::DECOMPRESS);
    reader.Put_To(sink);
    int count = 0;
    for (std::size_t i = 0; i < packed.size(); i += 17)
        count += reader.Put(packed.data() + i, static_cast<int>(std::min<std::size_t>(17, packed.size() - i)));
    count += reader.End();
    CHECK(count == MAP_CELL_TOTAL && restored == original);
}

void check_tail_block(int chunk)
{
    // A custom block size leaves exactly one cell for the last command.
    Bytes expected(chunk + 1, 0x55);
    expected.back() = 0x37;
    Bytes packed(256);
    BufferPipe sink(packed.data(), static_cast<int>(packed.size()));
    LCWPipe encoder(LCWPipe::COMPRESS, chunk);
    encoder.Put_To(sink);
    int n = encoder.Put(expected.data(), static_cast<int>(expected.size()));
    n += encoder.End();
    CHECK(n > 0 && n < static_cast<int>(packed.size()));
    BufferStraw source(packed.data(), n);
    LCWStraw decoder(LCWStraw::DECOMPRESS, chunk);
    decoder.Get_From(source);
    Bytes restored(expected.size());
    for (auto& cell : restored) CHECK(decoder.Get(&cell, 1) == 1);
    CHECK(restored == expected);

    std::fill(restored.begin(), restored.end(), 0);
    BufferPipe receiver(restored.data(), static_cast<int>(restored.size()));
    LCWPipe reader(LCWPipe::DECOMPRESS, chunk);
    reader.Put_To(receiver);
    CHECK(reader.Put(packed.data(), n) == static_cast<int>(restored.size()));
    CHECK(reader.End() == 0 && restored == expected);
}

// IFF pictures use the same decoder without the map's four-byte block headers.
// Exercise the file reader to include its length prefix and optional palette.
void check_picture()
{
    auto read = [](Bytes bytes, int expected, int capacity, bool shared = false, bool opened = false) {
        RAMFileClass file(bytes.data(), static_cast<int>(bytes.size()));
        Bytes pixels(capacity, 0);
        Buffer dest(pixels.data(), capacity);
        Buffer scratch(128);
        unsigned char palette[256 * 3]{};
        if (opened) CHECK(file.Open());
        CHECK(Load_Uncompress(file, shared ? dest : scratch, dest, palette) == expected);
        CHECK(file.Is_Open() == opened);
        if (expected) {
            CHECK(std::all_of(pixels.begin(), pixels.begin() + expected, [](auto c) { return c == 0x71; }));
            CHECK(palette[0] == 1 && palette[1] == 2 && palette[2] == 3);
        }
    };
    // 16 bytes after the length prefix. A 3-byte palette and a single 64000-byte fill.
    constexpr int size = 64000;
    const Bytes compressed{16, 0, LCW, 0, 0, 250, 0, 0, 3, 0, 1, 2, 3, 0xfe, 0, 250, 0x71, 0x80};
    read(compressed, size, size);
    read(compressed, size, size, true, true);
    read(compressed, 0, size - 1);
    for (std::size_t i = 0; i < compressed.size(); ++i)
        read(Bytes(compressed.begin(), compressed.begin() + i), 0, size);
    auto broken = compressed;
    broken.pop_back();
    --broken[0]; // The declared size is correct but the LCW end marker is missing.
    read(broken, 0, size);
    broken = compressed;
    broken[8] = 13; // Palette extends past the end of the file.
    read(broken, 0, size);
    broken = compressed;
    --broken[15]; // Fill produces fewer pixels than specified in the IFF header.
    read(broken, 0, size);
    const Bytes raw{14, 0, NOCOMPRESS, 0, 3, 0, 0, 0, 3, 0, 1, 2, 3, 0x71, 0x71, 0x71};
    read(raw, 3, 3, true, true);
    read(raw, 3, 3);
}

void word(Bytes& bytes, unsigned n)
{
    bytes.push_back(static_cast<std::uint8_t>(n));
    bytes.push_back(static_cast<std::uint8_t>(n >> 8));
}

void block(Bytes& packed, const Bytes& commands, unsigned size)
{
    word(packed, commands.size());
    word(packed, size);
    packed.insert(packed.end(), commands.begin(), commands.end());
}

void fill(Bytes& packed, unsigned size, std::uint8_t value)
{
    Bytes commands{0xfe};
    word(commands, size);
    commands.push_back(value);
    commands.push_back(0x80);
    block(packed, commands, size);
}

void reject(const Bytes& packed)
{
    Bytes result{42};
    CHECK(!ra2::decode_overlay_pack(packed, result) && result.empty());
}

void manual()
{
    // A literal followed by overlapping relative, short absolute and long
    // absolute copies. Split the next row between two uneven blocks.
    Bytes packed;
    block(packed, {0x82, 7, 8, 0x10, 2, 0xc1, 0, 0, 0xff, 6, 0, 0, 0, 0x80}, 16);
    fill(packed, 1, 0x44);
    fill(packed, block_size - 17, 0xee);
    Bytes expected(MAP_CELL_TOTAL, 0xee);
    for (int i = 0; i < 16; ++i) expected[i] = 7 + i % 2;
    expected[16] = 0x44;
    for (int i = block_size; i < MAP_CELL_TOTAL; i += block_size) {
        const auto value = static_cast<std::uint8_t>(i / block_size);
        fill(packed, block_size, value);
        std::fill_n(expected.begin() + i, block_size, value);
    }
    Bytes decoded;
    CHECK(ra2::decode_overlay_pack(packed, decoded) && decoded == expected);
    auto in_place = packed;
    CHECK(ra2::decode_overlay_pack(in_place, in_place) && in_place == expected);
    packed.pop_back();
    reject(packed);
    packed.push_back(0x80);
    packed.push_back(0xff);
    reject(packed);
    packed.pop_back();
    fill(packed, 1, 0);
    reject(packed);
    reject({});
    reject({0, 0, 0, 0});
    for (const auto& bad : std::vector<Bytes>{
             {0x81, 3}, {0xfe, 0, 32, 1, 0x80, 2}, {0xfe, 0, 31, 1, 0x80},
             {0xfe, 1, 32, 1, 0x80}, {0x82, 1}, {0x11, 2, 0x80},
             {0xc1, 0, 0, 0x80}, {0xff, 6, 0, 0, 0x80}, {0x81, 1, 0, 0, 0x80}}) {
        Bytes broken;
        block(broken, bad, block_size);
        for (int i = block_size; i < MAP_CELL_TOTAL; i += block_size)
            fill(broken, block_size, 11);
        reject(broken);
    }
}
} // namespace

int main()
{
    Bytes cells(MAP_CELL_TOTAL, 0xff);
    check_roundtrip(cells, 1);
    for (int y = 0; y < MAP_CELL_H; ++y) {
        cells[y * MAP_CELL_W + (y % 123)] = static_cast<std::uint8_t>(y);
        cells[y * MAP_CELL_W + 511] = static_cast<std::uint8_t>(y / 16);
    }
    check_roundtrip(cells, 1115);
    std::uint32_t state = 1;
    for (auto& cell : cells) {
        state = 1664525u * state + 1013904223u;
        cell = state >> 24;
    }
    check_roundtrip(cells, MAP_CELL_TOTAL);
    check_tail_block(4097);
    check_tail_block(1);
    check_picture();
    manual();
    std::puts("OverlayPack, OverlayDataPack and IFF picture LCW tests passed");
}
