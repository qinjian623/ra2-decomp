// SPDX-License-Identifier: GPL-3.0-or-later
// Read a plain, three-level MIX with and without resident ancestors.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <unistd.h>

#include "game_directory.h"
#include "mix.h"
#include "always.h"
#include "ccfile.h"
#include "cd.h"
#include "mixfile.h"

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "MIX cache check %d: %s\n", __LINE__, #expr); \
    return false; } } while (false)

namespace {
using Bytes = std::vector<unsigned char>;
constexpr char outer_name[] = "OUTER.MIX", middle_name[] = "MIDDLE.MIX";
constexpr char inner_name[] = "INNER.MIX", sample_name[] = "SAMPLE.BIN";
constexpr int header = 4 + 6 + 3 * 12;
constexpr int prefix = 3, suffix = 4;

Bytes archive(const char* name, const Bytes& contents)
{
    // Pad both ends with real entries so a wrong base or over-read is visible.
    const int n = int(contents.size());
    struct Entry { int id, start, length; };
    Entry index[] = {{int(ra2::mix_name_id("FIRST.BIN")), 0, prefix},
                     {int(ra2::mix_name_id(name)), prefix, n},
                     {int(ra2::mix_name_id("LAST.BIN")), prefix + n, suffix}};
    std::sort(index, index + 3, [](auto a, auto b) { return a.id < b.id; });
    Bytes bytes{0, 0, 0, 0, 3, 0};
    auto word = [&](unsigned value) {
        for (int i = 0; i < 32; i += 8) bytes.push_back((value >> i) & 255);
    };
    word(prefix + n + suffix);
    for (auto entry : index) {
        word(entry.id);
        word(entry.start);
        word(entry.length);
    }
    bytes.insert(bytes.end(), {0x91, 0x92, 0x93});
    bytes.insert(bytes.end(), contents.begin(), contents.end());
    bytes.insert(bytes.end(), {0x71, 0x72, 0x73, 0x74});
    return bytes;
}

bool write_file(const char* name, const Bytes& bytes)
{
    auto* file = std::fopen(name, "wb");
    if (!file) return false;
    const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    return std::fclose(file) == 0 && written == bytes.size();
}

bool read_file(const char* name, const Bytes& expected, bool mix_only = true)
{
    CCFileClass file(name);
    CHECK(mix_only ? file.Open_From_Mix() : file.Open());
    CHECK(!std::strcmp(file.File_Name(), name));
    const int length = int(expected.size());
    CHECK(file.Size() == length);
    CHECK(file.Seek(0, SEEK_CUR) == 0);
    Bytes found(length + 4, 0xcc);
    CHECK(file.Read(found.data(), length + 4) == length);
    CHECK(std::equal(expected.begin(), expected.end(), found.begin()) && found[length] == 0xcc);
    CHECK(file.Read(found.data(), 1) == 0);
    CHECK(file.Seek(-2, SEEK_END) == length - 2);
    CHECK(file.Seek(-1, SEEK_CUR) == length - 3);
    CHECK(file.Read(found.data(), 4) == 3);
    CHECK(std::equal(expected.end() - 3, expected.end(), found.begin()));
    if (mix_only) {
        CHECK(file.Seek(length + 10, SEEK_SET) == length);
        CHECK(file.Seek(-5, SEEK_SET) == 0);
    }
    file.Close();
    // Reopening a member must not open the physical archive or retain its
    // offset, even if the previous read was satisfied without a cache.
    CHECK(!std::strcmp(file.File_Name(), name));
    CHECK(mix_only ? file.Open_From_Mix() : file.Open());
    CHECK(file.Size() == length && file.Seek(0, SEEK_CUR) == 0);
    CHECK(file.Read(found.data(), length + 4) == length && found[length] == 0xcc);
    CHECK(std::equal(expected.begin(), expected.end(), found.begin()));
    file.Close();
    return true;
}

bool member(MixFileClass& owner, const char* name, const Bytes& expected, bool cached)
{
    MixFileClass* selected = nullptr;
    int start = -1, size = -1;
    void* pointer = &size;
    CHECK(MixFileClass::Offset(name, &pointer, &selected, &start, &size));
    CHECK(selected == &owner && start == header + prefix && size == int(expected.size()));
    CHECK(owner.Member_Offset(int(ra2::mix_name_id(name)), start, size));
    CHECK(start == header + prefix && size == int(expected.size()));
    CHECK((pointer != nullptr) == cached);
    if (cached) {
        CHECK(!std::memcmp(pointer, expected.data(), expected.size()));
        CHECK(MixFileClass::Retrieve(name) == pointer);
    }
    return read_file(name, expected);
}

bool exercise(bool cache_first)
{
    const Bytes sample{0, 0xff, 0x70, 0x11, 0, 0x71, 0x80, 0x22, 0x55};
    const auto inner = archive(sample_name, sample);
    const auto middle = archive(inner_name, inner);
    const auto outer = archive(middle_name, middle);
    CHECK(write_file(outer_name, outer));

    // External storage must outlive every handle that borrows it.
    const int length = int(inner.size()) - header;
    Bytes memory(length + 2, 0xaa);
    Buffer external(memory.data() + 1, length);
    unsigned char tiny_bytes[] = {0x31, 0x32};
    Buffer tiny(tiny_bytes, sizeof(tiny_bytes));
    MixFileClass a(outer_name, nullptr);
    CHECK(a.Entry_Count() == 3);
    if (cache_first) CHECK(a.Cache());
    MixFileClass b(middle_name, nullptr);
    MixFileClass c(inner_name, nullptr);
    CHECK(b.Entry_Count() == 3 && c.Entry_Count() == 3);
    CHECK(member(a, middle_name, middle, cache_first));
    CHECK(member(b, inner_name, inner, false));
    CHECK(member(c, sample_name, sample, false));

    if (!cache_first) CHECK(MixFileClass::Cache("outer.mix"));
    CHECK(member(a, middle_name, middle, true));
    CHECK(member(b, inner_name, inner, false));
    CHECK(member(c, sample_name, sample, false));
    CHECK(b.Cache());
    CHECK(member(b, inner_name, inner, true));
    CHECK(member(c, sample_name, sample, false));

    // A short buffer falls back to private storage. Another Cache call must
    // leave the bytes and address of the first successful cache unchanged.
    CHECK(c.Cache(&tiny));
    CHECK(tiny_bytes[0] == 0x31 && tiny_bytes[1] == 0x32);
    CHECK(member(c, sample_name, sample, true));
    const void* first = MixFileClass::Retrieve(sample_name);
    CHECK(c.Cache(&external) && MixFileClass::Retrieve(sample_name) == first);
    CHECK(memory == Bytes(length + 2, 0xaa));
    c.Free();
    CHECK(member(c, sample_name, sample, false));
    CHECK(MixFileClass::Cache(inner_name, &external));
    CHECK(MixFileClass::Retrieve(sample_name) == memory.data() + 1 + prefix);
    CHECK(memory.front() == 0xaa && memory.back() == 0xaa);
    CHECK(std::equal(inner.begin() + header, inner.end(), memory.begin() + 1));
    CHECK(member(c, sample_name, sample, true));

    const Bytes loose{5, 4, 3, 2, 1};
    CHECK(write_file(sample_name, loose));
    CHECK(read_file(sample_name, loose, false));
    CHECK(read_file(sample_name, sample));
    CHECK(std::remove(sample_name) == 0);

    // read_file closes the member before the underlying cache is released.
    CHECK(MixFileClass::Free(inner_name));
    CHECK(std::equal(inner.begin() + header, inner.end(), memory.begin() + 1));
    CHECK(member(c, sample_name, sample, false));
    b.Free();
    CHECK(member(c, sample_name, sample, false));
    a.Free();
    CHECK(member(a, middle_name, middle, false));
    CHECK(member(b, inner_name, inner, false));
    CHECK(member(c, sample_name, sample, false));

    // A short disk read after mounting must not publish a partial cache.
    CHECK(truncate(outer_name, outer.size() - 1) == 0);
    CHECK(!a.Cache());
    CHECK(write_file(outer_name, outer));
    CHECK(member(a, middle_name, middle, false));
    CHECK(a.Cache() && member(c, sample_name, sample, false));
    return true;
}
}

int main()
{
    char dir[] = "/tmp/ra2-mix.XXXXXX";
    if (!mkdtemp(dir) || !ra2::platform::set_game_directory(dir)) return 1;
    // All three test archives are temporary local files.
    CD::Set_Required_Disk(DISK_LOCAL);
    const bool ok = exercise(false) && exercise(true);
    MixFileClass::DestroyCache();
    std::remove(sample_name);
    std::remove(outer_name);
    if (!ra2::platform::set_game_directory("/") || rmdir(dir) != 0 || !ok) return 1;
    std::puts("Nested MIX offsets, seeks, cache ownership and reopen OK");
    return 0;
}
