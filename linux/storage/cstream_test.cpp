// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the same class factory and CONTENTS streams as src/saveload.cpp.
// The payload is synthetic and requires no game installation.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <unistd.h>
#include "always.h"
#include "cstream.h"
#include "memory_stream.h"
#include "save_contents.h"
#include "classfactory.h"
#include "isun.h"
#include "lzo.h"

#define CHECK(test)                                                                                      \
    do {                                                                                                 \
        if (!(test)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);                              \
            std::abort();                                                                                \
        }                                                                                                \
    } while (false)

// Only the game's global COM counter is needed from logic.cpp here.
ULONG COMRefCount;
_COM_SMARTPTR_TYPEDEF(ILinkStream, __uuidof(ILinkStream));

namespace
{
using Bytes = std::vector<unsigned char>;
constexpr DWORD create = STGM_SHARE_EXCLUSIVE | STGM_READWRITE | STGM_CREATE;
constexpr unsigned block = CStreamClass::BUFFER_SIZE;
constexpr WCHAR path[] = L"test.sav";

ILinkStreamPtr link_to(IStream* content)
{
    ILinkStreamPtr link;
    CHECK(link.CreateInstance(CLSID_CompressStream, nullptr, CLSCTX_INPROC | CLSCTX_LOCAL_SERVER) == S_OK);
    CHECK(link->Link_Stream(content) == S_OK);
    return link;
}

void rewind_stream(IStream* content)
{
    CHECK(content->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK);
}

void save(const Bytes& bytes, bool flush)
{
    IStoragePtr doc;
    CHECK(StgCreateDocfile(path, create, 0, &doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->CreateStream(L"CONTENTS", create, 0, 0, &content) == S_OK);
    auto link = link_to(content);
    IStreamPtr stream(link);
    ULONG count = 1;
    CHECK(stream->Write(bytes.data(), 0, &count) == S_OK && !count);
    // Cover a partly filled buffer, a direct full block and a tail.
    const unsigned first = std::min<unsigned>(bytes.size(), 7);
    CHECK(stream->Write(bytes.data(), first, &count) == S_OK && count == first);
    CHECK(stream->Write(bytes.data() + first, bytes.size() - first, &count) == S_OK &&
          count == bytes.size() - first);
    if (flush) {
        CHECK(stream->Commit(0) == S_OK);
        CHECK(stream->Commit(0) == S_OK);
    }
    CHECK(link->Unlink_Stream(nullptr) == S_OK);
    content.Release();
    CHECK(doc->Commit(0) == S_OK);
}

void check_bytes(IStream* content, const Bytes& bytes)
{
    rewind_stream(content);
    auto link = link_to(content);
    IStreamPtr stream(link);
    Bytes actual(bytes.size());
    for (unsigned i = 0; i < actual.size();) {
        const auto n = std::min<unsigned>(11983, actual.size() - i);
        ULONG count = 0;
        CHECK(stream->Read(actual.data() + i, n, &count) == S_OK && count == n);
        i += n;
    }
    CHECK(actual == bytes);
    IUnknownPtr underlying;
    CHECK(link->Unlink_Stream(&underlying) == S_OK && underlying.GetInterfacePtr() == content);
}

void load(const Bytes& bytes)
{
    IStoragePtr doc;
    CHECK(StgOpenStorage(path, nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->OpenStream(L"CONTENTS", nullptr, STGM_SHARE_EXCLUSIVE, 0, &content) == S_OK);
    STATSTG stat{};
    CHECK(content->Stat(&stat, STATFLAG_NONAME) == S_OK);
    unsigned total = 0;
    ULARGE_INTEGER offset{};
    while (offset.QuadPart < stat.cbSize.QuadPart) {
        unsigned sizes[2];
        CHECK(content->Read(sizes, sizeof(sizes), nullptr) == S_OK);
        // Even incompressible input must fit the original reader's buffers.
        CHECK(sizes[0] && sizes[0] <= block && sizes[1] && sizes[1] <= block);
        total += sizes[1];
        LARGE_INTEGER skip{};
        skip.QuadPart = sizes[0];
        CHECK(content->Seek(skip, STREAM_SEEK_CUR, &offset) == S_OK);
    }
    CHECK(offset.QuadPart == stat.cbSize.QuadPart && total == bytes.size());
    check_bytes(content, bytes);
    // Deferred errors during the last partial block must reach Save_Game.
    auto link = link_to(content);
    IStreamPtr stream(link);
    CHECK(stream->Write(bytes.data(), 1, nullptr) == S_OK);
    CHECK(link->Unlink_Stream(nullptr) == STG_E_ACCESSDENIED);
}

Bytes frame(unsigned plain, const Bytes& data, unsigned packed)
{
    const unsigned header[] = {packed, plain};
    Bytes result(sizeof(header));
    std::memcpy(result.data(), header, sizeof(header));
    result.insert(result.end(), data.begin(), data.end());
    return result;
}

void fixtures(const Bytes& random)
{
    IStoragePtr doc;
    CHECK(StgCreateDocfile(path, create, 0, &doc) == S_OK);
    IStreamPtr content;
    auto insert = [&](const Bytes& raw) {
        content.Release();
        CHECK(doc->CreateStream(L"CONTENTS", create, 0, 0, &content) == S_OK);
        CHECK(content->Write(raw.data(), raw.size(), nullptr) == S_OK);
        rewind_stream(content);
    };
    // A speech terminator split across four blocks, followed by two theme
    // IDs. A legacy writer labels its last short block as a full 64 KiB.
    const Bytes tail{'r', 'a', 0x45, 0x78, 0x6f, 0x56, 0, 1, 2, 3, 4, 5, 6, 7};
    Bytes packed_tail;
    for (unsigned i = 0; i < tail.size(); ++i) {
        auto piece = frame(i + 1 == tail.size() ? block : 1, {18, tail[i], 17, 0, 0}, 5);
        packed_tail.insert(packed_tail.end(), piece.begin(), piece.end());
    }
    insert(packed_tail);
    ra2::storage::SaveContents checked;
    CHECK(ra2::storage::inspect_contents(content, checked, 12));
    CHECK(checked.blocks == tail.size() && checked.bytes == tail.size());
    check_bytes(content, tail);
    packed_tail[2 * 13 + 9] ^= 1; // Well-formed LZO, wrong speech tag.
    insert(packed_tail);
    CHECK(ra2::storage::inspect_contents(content, checked));
    CHECK(!ra2::storage::inspect_contents(content, checked, 12));

    auto reject = [&](const Bytes& raw, unsigned prefix = 0) {
        insert(raw);
        auto link = link_to(content);
        IStreamPtr stream(link);
        ULONG read = 99;
        unsigned char output[4] = {0xee, 0xee, 0xee, 0xee};
        CHECK(stream->Read(output, sizeof(output), &read) == STG_E_DOCFILECORRUPT);
        CHECK(read == prefix && output[prefix] == 0xee);
        CHECK(FAILED(stream->Read(output, 1, &read)) && !read);
        CHECK(FAILED(link->Unlink_Stream(nullptr)));
    };

    const Bytes abc = {20, 'a', 'b', 'c', 17, 0, 0};
    const Bytes old = frame(block, abc, abc.size());
    insert(old);
    {
        // CStreamClass::Clone delegates to the raw CONTENTS stream.
        auto link = link_to(content);
        IStreamPtr stream(link), clone;
        CHECK(stream->Clone(&clone) == S_OK);
        unsigned header[2]{};
        CHECK(clone->Read(header, sizeof(header), nullptr) == S_OK);
        CHECK(header[0] == abc.size() && header[1] == block);
        ULARGE_INTEGER pos{};
        CHECK(stream->Seek({}, STREAM_SEEK_CUR, &pos) == S_OK && pos.QuadPart == 0);
        IStreamPtr copy;
        CHECK(ra2::storage::memory_stream(&copy) == S_OK);
        pos.QuadPart = old.size();
        ULARGE_INTEGER count{};
        CHECK(stream->CopyTo(copy, pos, nullptr, &count) == S_OK && count.QuadPart == old.size());
        CHECK(copy->Seek({}, STREAM_SEEK_SET, nullptr) == S_OK);
        Bytes data(old.size());
        CHECK(copy->Read(data.data(), data.size(), nullptr) == S_OK && data == old);
        CHECK(link->Unlink_Stream(nullptr) == S_OK);
    }
    check_bytes(content, {'a', 'b', 'c'});
    reject(old, 3); // The 64 KiB tag must not expose any uninitialized tail.
    Bytes bad = old;
    bad.insert(bad.end(), old.begin(), old.end());
    reject(bad); // The old size discrepancy is only valid at EOF.
    for (unsigned n = 0; n < old.size(); ++n)
        reject(Bytes(old.begin(), old.begin() + n));
    for (unsigned n : {0u, 1u, 2u, 4u, block + 1, ~0u})
        reject(frame(n, abc, abc.size()));
    for (unsigned n : {0u, 1u, 6u, 8u, 70000u, ~0u})
        reject(frame(3, abc, n));
    reject(frame(3, {17, 0, 0}, 3));                  // Empty block
    reject(frame(3, {16, 0, 0}, 3));                  // Truncated length
    reject(frame(3, {18, 1, 64, 1, 17, 0, 0}, 7));   // Out-of-range match
    reject(frame(3, {20, 1, 2, 3, 17, 0, 0, 9}, 8)); // Trailing bytes
    reject(frame(3, {20, 1, 2, 3, 18, 0, 0}, 7));    // Invalid end marker
    reject(frame(block, Bytes(block, 0), block));      // No terminating length
    reject(frame(block, Bytes(70000, 0), 70000));      // Complete oversized input
    Bytes expansion{18, 'x', 32};
    expansion.insert(expansion.end(), 257, 0);
    expansion.insert(expansion.end(), {1, 0, 0, 17, 0, 0});
    reject(frame(block, expansion, expansion.size())); // Match expands beyond 64 KiB

    // Prove that the original compressor can overrun a 64 KiB destination.
    // The Linux reader accepts these older full incompressible blocks too.
    Bytes packed(block + block / 16 + 64 + 3), dictionary(LZO1X_MEM_COMPRESS);
    unsigned n = packed.size();
    CHECK(lzo1x_1_compress(random.data(), block, packed.data(), &n, dictionary.data()) == LZO_E_OK);
    CHECK(n > block && n <= packed.size());
    packed.resize(n);
    insert(frame(block, packed, n));
    check_bytes(content, Bytes(random.begin(), random.begin() + block));
}
} // namespace

int main()
{
    char directory[] = "ra2-cstream-XXXXXX";
    CHECK(mkdtemp(directory) && chdir(directory) == 0);
    DWORD cookie = 0;
    CHECK(CoRegisterClassObject(CLSID_CompressStream, new TClassFactory<CStreamClass>,
                                CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie) == S_OK);
    Bytes random(2 * block + 157);
    unsigned seed = 314159;
    for (auto& b : random) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        b = seed;
    }
    for (unsigned n : {1u, 13u, 14u, block - 1, block, block + 1, 2 * block + 157}) {
        Bytes bytes(random.begin(), random.begin() + n);
        save(bytes, n % 2 == 0);
        load(bytes);
        std::fill(bytes.begin(), bytes.end(), 0xab);
        save(bytes, n % 2 != 0);
        load(bytes);
    }
    // Exercise the long-distance match instructions in the original codec.
    Bytes repeated(random.begin(), random.begin() + block / 2);
    repeated.insert(repeated.end(), random.begin(), random.begin() + block / 2);
    save(repeated, false);
    load(repeated);
    fixtures(random);
    CHECK(CoRevokeClassObject(cookie) == S_OK && COMRefCount == 0);
    CHECK(unlink("test.sav") == 0 && chdir("..") == 0 && rmdir(directory) == 0);
}
