// SPDX-License-Identifier: GPL-3.0-or-later
#include "mix.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unistd.h>

using Bytes = std::vector<std::uint8_t>;
using ra2::mix_name_id;
using ra2::MixArchive;
using ra2::read_mix_asset;

namespace
{
void check(bool ok, const char *reason)
{
    if (!ok)
        throw std::runtime_error(reason);
}

template <class F> void rejects(F operation, const char *reason)
{
    try {
        operation();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error(reason);
}

struct Fixture {
    char path[24] = "mix-test-XXXXXX";
    Fixture()
    {
        int fd = ::mkstemp(path);
        check(fd >= 0, "cannot create MIX fixture");
        ::close(fd);
    }
    ~Fixture() { ::unlink(path); }

    void write(const Bytes &data) const
    {
        std::ofstream out(path, std::ios::binary);
        if (!data.empty())
            out.write(reinterpret_cast<const char *>(data.data()), data.size());
        out.close();
        check(bool(out), "cannot write MIX fixture");
    }
};

// IDs computed independently over the padded uppercase bytes with zlib CRC32.
void check_names()
{
    check(mix_name_id("a") == 0xeb978531, "one-byte remainder");
    check(mix_name_id("Ab") == 0x421faa6e, "two-byte remainder");
    check(mix_name_id("abc") == 0x33aff496, "three-byte remainder");
    check(mix_name_id("test") == 0xeeea93b8, "exact block");
    check(mix_name_id("TesT.SHp") == 0x9828b7c4, "two whole blocks");
    check(mix_name_id("InNeR.Mix") == 0x305adeac, "mixed case, repeated byte");
    check(mix_name_id("RuLeSmD.ini") == 0x8218f9f4, "mixed case, length marker");
    rejects([] { mix_name_id(""); }, "empty name");
    rejects([] { mix_name_id(std::string_view("a\0b", 3)); }, "embedded NUL");
    rejects([] { mix_name_id(std::string(260, 'a')); }, "oversized name");
}

void check_entries(const Fixture &f)
{
    // Legacy directory. Two entries and one empty entry, in signed ID order.
    const Bytes legacy{3,    0,    5,    0,    0, 0, 0xc4, 0xb7, 0x28, 0x98, 0, 0,
                       0,    0,    2,    0,    0, 0,                               // TEST.SHP
                       0xf7, 0x43, 0x97, 0x2e, 5, 0, 0,    0,    0,    0,    0, 0, // EMPTY
                       0x9b, 0xee, 0xad, 0x5f, 2, 0, 0,    0,    3,    0,    0, 0, // TEST.PAL
                       1,    2,    3,    4,    5};
    f.write(legacy);
    const MixArchive archive(f.path);
    check(archive.contains("test.shp") && !archive.contains("missing"), "contains");
    check(archive.read("teSt.pal", 3) == Bytes{3, 4, 5}, "palette bytes");
    check(archive.read("empty", 0).empty(), "empty entry");
    check(archive.read("TEST.shp") == Bytes{1, 2}, "sprite bytes");
    rejects([&] { archive.read("test.pal", 2); }, "size limit");
    rejects([&] { archive.read("missing"); }, "missing entry");
    rejects([&] { archive.open("test.shp"); }, "entry not an archive");

    // Flagged directory with no digest. Child starts at a non-zero offset.
    Bytes outer{0,    0,    0, 0, 1, 0, 49, 0, 0, 0, 0xac, 0xde,
                0x5a, 0x30, 2, 0, 0, 0, 47, 0, 0, 0, 0xfa, 0xfb};
    outer.insert(outer.end(), legacy.begin(), legacy.end());
    f.write(outer);
    const auto child = MixArchive(f.path).open("inner.mix");
    check(child.read("test.shp") == Bytes{1, 2}, "nested archive lifetime");
    auto root = std::string(f.path);
    check(read_mix_asset(root + ":InneR.MIX:test.Pal") == Bytes{3, 4, 5}, "nested path");
    rejects([&] { read_mix_asset(root + ":inner.mix:test.pal", 2); }, "nested read limit");
    rejects([&] { read_mix_asset(root + "::test.pal"); }, "empty child name");
    rejects([&] { read_mix_asset(root + ":"); }, "empty file name");
    rejects([&] { read_mix_asset(root); }, "missing separator");
    outer[18] = 46;
    f.write(outer);
    rejects([&] { MixArchive(f.path).open("inner.mix"); }, "child escapes its own range");
    f.write({});
    rejects([&] { child.read("test.shp"); }, "file truncated after opening");
}

void check_malformed(const Fixture &f)
{
    // One digest-bearing archive containing the bytes "abc".
    const Bytes flagged{0,    0,    1,    0,    1,    0,    3,    0,    0,    0,    0xc4, 0xb7,
                        0x28, 0x98, 0,    0,    0,    0,    3,    0,    0,    0,    'a',  'b',
                        'c',  0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e, 0x25,
                        0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
    f.write(flagged);
    check(MixArchive(f.path).read("test.shp") == Bytes{'a', 'b', 'c'}, "digest boundary");
    auto malformed = [&](const Bytes &data) {
        f.write(data);
        rejects([&] { MixArchive a(f.path); }, "malformed archive accepted");
    };
    for (std::size_t i = 0; i < flagged.size(); ++i)
        malformed({flagged.begin(), flagged.begin() + i});
    malformed({0, 0, 2, 0});                   // encrypted
    malformed({0, 0, 4, 0, 0, 0, 0, 0, 0, 0}); // unknown flag
    malformed({2, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0,
               0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}); // duplicate ID
    for (unsigned pos : {6, 14, 18}) {
        auto bad = flagged;
        std::fill_n(bad.begin() + pos, 4, 0xff);
        malformed(bad);
    }
    auto bad = flagged;
    bad[18] = 4;
    malformed(bad); // entry extending into the digest
}
} // namespace

int main()
try {
    Fixture f;
    check_names();
    check_entries(f);
    check_malformed(f);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
