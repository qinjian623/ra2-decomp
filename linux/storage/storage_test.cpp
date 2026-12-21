// SPDX-License-Identifier: GPL-3.0-or-later
#include "document.h"
#include "memory_stream.h"
#include "save_document.h"
#include <sys/stat.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <unistd.h>

#define CHECK(test)                                                                                      \
    do {                                                                                                 \
        if (!(test)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);                              \
            std::abort();                                                                                \
        }                                                                                                \
    } while (false)

namespace
{
using namespace ra2::storage;
constexpr DWORD rw = STGM_SHARE_EXCLUSIVE | STGM_READWRITE;
constexpr DWORD ro = STGM_SHARE_EXCLUSIVE;

void rejected(const Bytes& data)
{
    try {
        const auto streams = decode_compound(data);
        validate_metadata(streams);
    } catch (const Malformed&) {
        return;
    }
    CHECK(false);
}

void sector_test()
{
    Streams streams;
    for (U32 size : {0u, 1u, 63u, 64u, 65u, 4095u, 4096u, 4097u}) {
        auto name = std::to_string(size);
        streams.emplace(Name(name.begin(), name.end()), Bytes(size, static_cast<Byte>(size)));
    }
    auto good = encode_compound(streams);
    CHECK(decode_compound(good) == streams);
    auto bad = good;
    bad.pop_back();
    rejected(bad);
    bad = good;
    put32(&bad[44], 0xffffffff); // Oversized FAT
    rejected(bad);
    bad = good;
    put32(&bad[48], 0x7fffffff); // Invalid directory sector
    rejected(bad);
    bad = good;
    const auto directory = 512 * (1 + u32(&good[48]));
    const auto fat = 512 * (1 + u32(&good[76]));
    const auto mini_fat = 512 * (1 + u32(&good[60]));
    bad[directory + 67] = 0; // Wine IStorage::CopyTo
    CHECK(decode_compound(bad) == streams);
    bad[directory + 67] = 2;
    rejected(bad);
    bad = good;
    put32(&bad[fat], 0); // Directory loop
    rejected(bad);
    bad = good;
    put32(&bad[mini_fat], 0); // A mini-stream loops instead of terminating
    rejected(bad);
    bad = good;
    put32(&bad[directory + 76], 0); // Directory points back to the root
    rejected(bad);
    bad = good;
    put32(&bad[directory + 128 + 124], 1); // A 64-bit size in a v3 stream
    rejected(bad);
    bad = good;
    put32(&bad[directory + 3 * 128 + 116], 0); // Alias two mini-sectors
    rejected(bad);
    bad = good;
    put32(&bad[directory + 7 * 128 + 116], 0); // Ordinary stream overlaps directory
    rejected(bad);

    streams.emplace(u"CONTENTS", Bytes(9 * 1024 * 1024 + 7, 0x55));
    good = encode_compound(streams);
    CHECK(u32(&good[72]) > 0 && decode_compound(good) == streams);
    const auto extension = 512 * (1 + u32(&good[68]));
    put32(&good[extension], u32(&good[76])); // Duplicate FAT sector in the DIFAT
    rejected(good);
}

void preview_test()
{
    Streams metadata{{summary, empty_summary()}, {u"Player House", Bytes{65, 0, 0, 0}}};
    auto streams = metadata;
    streams.emplace(u"CONTENTS", Bytes(64u << 10));
    auto file = encode_compound(streams);
    // CONTENTS sorts first. An invalid first sector must fail a full read,
    // while a preview should never follow the CONTENTS chain.
    const auto directory = 512 * (1 + u32(&file[48]));
    put32(&file[directory + 128 + 116], 0x7fffffff);
    rejected(file);
    FILE* tmp = std::tmpfile();
    CHECK(tmp && std::fwrite(file.data(), 1, file.size(), tmp) == file.size());
    CHECK(!std::fflush(tmp));
    CHECK(read_compound_metadata(fileno(tmp), file.size()) == metadata);
    CHECK(!std::fclose(tmp));
}

void metadata_test()
{
    auto set = empty_summary();
    auto bad = set;
    put32(&bad[44], 0xfffffffc);
    rejected(encode_compound({{summary, bad}}));
    bad = set;
    put32(&bad[60], 8); // Overlapping table and property value
    rejected(encode_compound({{summary, bad}}));
    bad = set;
    put32(&bad[52], 0x80000000);
    rejected(encode_compound({{summary, bad}}));
    bad = set;
    put32(&bad[56], 2);
    put32(&bad[64], VT_LPWSTR);
    put32(&bad[68], 0x80000001);
    rejected(encode_compound({{summary, bad}}));
    rejected(encode_compound({{u"Scenario Description", Bytes{65, 0, 66, 0}}}));
    rejected(encode_compound({{u"Internal version", Bytes(3)}}));
    rejected(encode_compound({{u"Player HOUSE", Bytes(130)}}));
    Bytes player;
    for (int i = 0; i < 24; ++i)
        player.insert(player.end(), {0x4e, 0x75});
    player.insert(player.end(), {0, 0}); // Fits UTF-16 but exceeds the UTF-8 destination.
    rejected(encode_compound({{u"Player Name", player}}));
}

void copy_test()
{
    IStream *src = nullptr, *dst = nullptr, *clone = nullptr;
    CHECK(memory_stream(&src) == S_OK && memory_stream(&dst) == S_OK);
    CHECK(src->Write("abcdef", 6, nullptr) == S_OK);
    CHECK(src->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK);
    ULARGE_INTEGER amount{}, read{}, written{};
    amount.QuadPart = 3;
    CHECK(src->CopyTo(nullptr, amount, &read, &written) == STG_E_INVALIDPOINTER);
    CHECK(src->CopyTo(dst, amount, &read, &written) == S_OK);
    CHECK(read.QuadPart == 3 && written.QuadPart == 3);
    amount.QuadPart = std::numeric_limits<std::uint64_t>::max();
    CHECK(src->CopyTo(dst, amount, &read, &written) == S_OK);
    CHECK(read.QuadPart == 3 && written.QuadPart == 3);
    CHECK(src->CopyTo(dst, amount, &read, &written) == S_OK && !read.QuadPart && !written.QuadPart);
    CHECK(dst->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK);
    char raw[10]{};
    CHECK(dst->Read(raw, 6, nullptr) == S_OK && !std::memcmp(raw, "abcdef", 6));

    // A clone writing two bytes ahead must see the original source, even
    // when it extends the stream. Copying to self advances the same cursor twice.
    CHECK(src->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK && src->Clone(&clone) == S_OK);
    LARGE_INTEGER offset{};
    offset.QuadPart = 2;
    CHECK(clone->Seek(offset, STREAM_SEEK_SET, nullptr) == S_OK);
    CHECK(src->CopyTo(clone, amount, nullptr, nullptr) == S_OK);
    CHECK(src->CopyTo(src, amount, &read, &written) == S_OK && read.QuadPart == 2 && written.QuadPart == 2);
    CHECK(src->Seek({}, STREAM_SEEK_CUR, &written) == S_OK && written.QuadPart == sizeof(raw));
    CHECK(clone->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK);
    CHECK(clone->Read(raw, sizeof(raw), nullptr) == S_OK && !std::memcmp(raw, "ababcdefef", sizeof(raw)));
    CHECK(!clone->Release() && !src->Release() && !dst->Release());
}

void streams_test(IStorage* doc)
{
    IStream *s = nullptr, *other = nullptr;
    CHECK(doc->CreateStream(L"invalid/name", rw, 0, 0, &s) == STG_E_INVALIDNAME && !s);
    CHECK(doc->CreateStream(L"CONTENTS", rw | STGM_CREATE, 0, 0, &s) == S_OK);
    CHECK(doc->OpenStream(L"contents", nullptr, ro, 0, &other) == STG_E_SHAREVIOLATION && !other);
    void* result = nullptr;
    CHECK(s->QueryInterface(IID_ISequentialStream, &result) == S_OK && result == s);
    CHECK(s->Release() == 1);
    ULONG n = 0;
    const char text[] = "stream";
    CHECK(s->Write(text, sizeof(text), &n) == S_OK && n == sizeof(text));
    LARGE_INTEGER move{};
    ULARGE_INTEGER position{};
    move.QuadPart = std::numeric_limits<std::int64_t>::min();
    CHECK(FAILED(s->Seek(move, STREAM_SEEK_CUR, nullptr)));
    move.QuadPart = 3;
    CHECK(s->Seek(move, STREAM_SEEK_END, &position) == S_OK && position.QuadPart == sizeof(text) + 3);
    CHECK(s->Write(text, 1, nullptr) == S_OK);
    move.QuadPart = 0;
    CHECK(s->Seek(move, STREAM_SEEK_SET, nullptr) == S_OK);
    char copy[12]{};
    CHECK(s->Read(copy, sizeof(copy), &n) == S_FALSE && n == sizeof(text) + 4);
    CHECK(!std::memcmp(copy, text, sizeof(text)) && copy[7] == 0 && copy[10] == 's');
    CHECK(s->Read(copy, 1, &n) == S_FALSE && !n);
    position.QuadPart = std::numeric_limits<std::uint64_t>::max();
    CHECK(s->SetSize(position) == STG_E_MEDIUMFULL);
    position.QuadPart = sizeof(text);
    CHECK(s->SetSize(position) == S_OK && s->Commit(0) == S_OK);
    STATSTG stat{};
    CHECK(s->Stat(&stat, STATFLAG_NONAME) == S_OK && stat.cbSize.QuadPart == sizeof(text));

    // Clone starts at the current offset. Writes are shared, cursor movement is not.
    move.QuadPart = 1;
    CHECK(s->Seek(move, STREAM_SEEK_SET, nullptr) == S_OK);
    CHECK(s->Clone(nullptr) == STG_E_INVALIDPOINTER);
    CHECK(s->Clone(&other) == S_OK && other && other != s);
    CHECK(other->Write("T", 1, nullptr) == S_OK);
    CHECK(s->Read(copy, 2, nullptr) == S_OK && !std::memcmp(copy, "Tr", 2));
    CHECK(other->Read(copy, 1, nullptr) == S_OK && copy[0] == 'r');
    CHECK(s->Release() == 0);
    CHECK(doc->OpenStream(L"contents", nullptr, ro, 0, &s) == STG_E_SHAREVIOLATION && !s);
    CHECK(other->Seek(move, STREAM_SEEK_SET, nullptr) == S_OK);
    CHECK(other->Write("t", 1, nullptr) == S_OK && !other->Release());
    CHECK(doc->OpenStream(L"contents", nullptr, ro, 0, &s) == S_OK && !s->Release());
    CHECK(doc->CreateStream(L"contents", rw, 0, 0, &s) == STG_E_FILEALREADYEXISTS && !s);
}

void properties_test(IStorage* doc)
{
    void* result = nullptr;
    CHECK(doc->QueryInterface(IID_IPropertySetStorage, &result) == S_OK && result);
    auto* set = static_cast<IPropertySetStorage*>(result);
    IPropertyStorage* props = nullptr;
    CHECK(set->Open(FMTID_SummaryInformation, rw, &props) == STG_E_FILENOTFOUND);
    CHECK(set->Create(FMTID_SummaryInformation, nullptr, 0, STGM_CREATE | rw, &props) == S_OK);
    PROPSPEC keys[3]{};
    PROPVARIANT values[3]{};
    for (auto& key : keys)
        key.ulKind = PRSPEC_PROPID;
    keys[0].propid = 2;
    keys[1].propid = 101;
    keys[2].propid = 13;
    WCHAR title[] = L"\u4e2d\u6587";
    values[0].vt = VT_LPWSTR;
    values[0].pwszVal = title;
    values[1].vt = VT_I4;
    values[1].lVal = -8;
    values[2].vt = VT_FILETIME;
    values[2].filetime = {0x12345678, 0x23456789};
    CHECK(props->WriteMultiple(3, keys, values, PID_FIRST_USABLE) == S_OK);
    title[0] = 0;
    values[0].vt = VT_I4;
    CHECK(FAILED(props->WriteMultiple(1, keys, values, PID_FIRST_USABLE)));
    CHECK(props->Release() == 0);
    CHECK(set->Open(FMTID_SummaryInformation, rw, &props) == S_OK);
    CHECK(props->ReadMultiple(3, keys, values) == S_OK);
    CHECK(values[0].vt == VT_LPWSTR && values[0].pwszVal[0] == 0x4e2d && !values[0].pwszVal[2]);
    CHECK(values[1].vt == VT_I4 && values[1].lVal == -8);
    CHECK(values[2].vt == VT_FILETIME && values[2].filetime.dwHighDateTime == 0x23456789);
    for (auto& value : values)
        CHECK(PropVariantClear(&value) == S_OK && value.vt == VT_EMPTY);
    keys[0].propid = 999;
    CHECK(props->ReadMultiple(1, keys, values) == S_FALSE && values[0].vt == VT_EMPTY);
    CHECK(props->Release() == 0);
    CHECK(set->Release() == 1);
}

void unicode_filename_test()
{
    auto save = [](const WCHAR* name, char value) {
        IStorage* doc = nullptr;
        IStream* stream = nullptr;
        CHECK(StgCreateDocfile(name, rw | STGM_CREATE, 0, &doc) == S_OK);
        CHECK(doc->CreateStream(L"CONTENTS", rw, 0, 0, &stream) == S_OK);
        CHECK(stream->Write(&value, 1, nullptr) == S_OK && !stream->Release());
        CHECK(doc->Commit(0) == S_OK && !doc->Release());
    };
    auto read = [](const WCHAR* name, bool inspect = false) {
        IStorage* doc = nullptr;
        IStream* stream = nullptr;
        if (inspect)
            CHECK(open_save_for_inspection(name, true, &doc) == S_OK);
        else
            CHECK(StgOpenStorage(name, nullptr, ro, nullptr, 0, &doc) == S_OK);
        CHECK(doc->OpenStream(L"CONTENTS", nullptr, ro, 0, &stream) == S_OK);
        char value = 0;
        CHECK(stream->Read(&value, 1, nullptr) == S_OK && !stream->Release());
        CHECK(!doc->Release());
        return value;
    };
    save(L"Été.SAV", 'a');
    CHECK(read(L"ÉTÉ.sav") == 'a');
    save(L"ÉTÉ.sav", 'b');
    CHECK(read(L"Été.SAV") == 'b');
    CHECK(unlink("Été.SAV") == 0 && access("ÉTÉ.sav", F_OK) != 0);

    // Keep a read-only installation and a private save folder side by side.
    CHECK(ra2::files::set_root("."));
    const auto sandbox = ra2::files::game_root();
    const auto saves = sandbox + "/存档";
    CHECK(mkdir("game", 0700) == 0 && mkdir(saves.c_str(), 0700) == 0);
    CHECK(ra2::files::set_root("game"));
    save(L"SAVE12AB.SAV", 'g');
    CHECK(chmod(".", 0555) == 0 && ra2::files::set_save_directory(saves.c_str()));
    IStorage* doc = nullptr;
    CHECK(StgOpenStorage(L"save12ab.sav", nullptr, ro, nullptr, 0, &doc) == STG_E_FILENOTFOUND);
    save(L"SAVE12AB.SAV", 'a');
    CHECK(read(L".\\save12ab.sav") == 'a');
    save(L"C:\\Save12ab.Sav", 'b');
    CHECK(read(L"SAVE12AB.SAV") == 'b');
    CHECK(read(L"SAVE12AB.SAV", true) == 'g');
    WCHAR external[4096]{};
    CHECK(MultiByteToWideChar(CP_UTF8, 0, (saves + "/SAVE12AB.SAV").c_str(), -1, external, 4096));
    CHECK(FAILED(StgOpenStorage(external, nullptr, ro, nullptr, 0, &doc)));
    CHECK(read(external, true) == 'b');
    CHECK(ra2::files::set_save_directory(nullptr) && read(L"SAVE12AB.SAV") == 'g');
    CHECK(chmod(".", 0700) == 0 && unlink("SAVE12AB.SAV") == 0);
    CHECK(ra2::files::set_root(sandbox.c_str()));
    CHECK(unlink((saves + "/SAVE12AB.SAV").c_str()) == 0);
    CHECK(rmdir(saves.c_str()) == 0 && rmdir("game") == 0);
}

void file_test()
{
    char directory[] = "ra2-storage-XXXXXX";
    CHECK(mkdtemp(directory));
    int before = ::open(".", O_RDONLY | O_DIRECTORY);
    CHECK(before >= 0 && chdir(directory) == 0);
    IStorage *doc = nullptr, *other = nullptr;
    CHECK(StgOpenStorage(L"missing.sav", nullptr, ro, nullptr, 0, &doc) == STG_E_FILENOTFOUND);
    CHECK(FAILED(StgCreateDocfile(L"../bad.sav", rw | STGM_CREATE, 0, &doc)));
    CHECK(StgCreateDocfile(L"Test.sav", rw | STGM_CREATE, 0, &doc) == S_OK);
    streams_test(doc);
    properties_test(doc);
    CHECK(doc->Commit(0) == S_OK);
    CHECK(StgOpenStorage(L"test.SAV", nullptr, ro, nullptr, 0, &other) == STG_E_SHAREVIOLATION && !other);
    CHECK(doc->Release() == 0);

    // An invalid replacement must not damage the previous version.
    CHECK(StgCreateDocfile(L"test.SAV", rw | STGM_CREATE, 0, &doc) == S_OK);
    IStream* bad = nullptr;
    CHECK(doc->CreateStream(L"Player House", rw, 0, 0, &bad) == S_OK);
    CHECK(bad->Write("x", 1, nullptr) == S_OK && !bad->Release());
    CHECK(doc->Commit(0) == STG_E_DOCFILECORRUPT && !doc->Release());
    CHECK(StgOpenStorage(L"test.SAV", nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &doc) == S_OK);
    IStream* reader = nullptr;
    CHECK(doc->OpenStream(L"contents", nullptr, ro, 0, &reader) == S_OK && !doc->Release());
    IStream* clone = nullptr;
    CHECK(reader->Clone(&clone) == S_OK && clone);
    char text[7]{};
    CHECK(reader->Read(text, sizeof(text), nullptr) == S_OK && !std::strcmp(text, "stream"));
    CHECK(reader->Write(text, 1, nullptr) == STG_E_ACCESSDENIED && !reader->Release());
    text[0] = 0;
    CHECK(clone->Read(text, sizeof(text), nullptr) == S_OK && !std::strcmp(text, "stream"));
    CHECK(clone->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK);
    ULARGE_INTEGER one{};
    one.QuadPart = 1;
    CHECK(clone->CopyTo(clone, one, nullptr, nullptr) == STG_E_ACCESSDENIED);
    CHECK(clone->Write(text, 1, nullptr) == STG_E_ACCESSDENIED && !clone->Release());
    CHECK(symlink("Test.sav", "link.sav") == 0);
    CHECK(FAILED(StgOpenStorage(L"link.sav", nullptr, ro, nullptr, 0, &doc)));
    CHECK(FAILED(StgCreateDocfile(L"link.sav", rw | STGM_CREATE, 0, &doc)));
    CHECK(unlink("link.sav") == 0);
    CHECK(truncate("Test.sav", static_cast<off_t>(max_file) + 512) == 0);
    CHECK(StgOpenStorage(L"Test.sav", nullptr, ro, nullptr, 0, &doc) == STG_E_DOCFILECORRUPT);
    CHECK(unlink("Test.sav") == 0);
    unicode_filename_test();
    CHECK(fchdir(before) == 0 && close(before) == 0 && rmdir(directory) == 0);
}
} // namespace

int main()
{
    sector_test();
    preview_test();
    metadata_test();
    copy_test();
    file_test();
    return 0;
}
