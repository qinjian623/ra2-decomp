// SPDX-License-Identifier: GPL-3.0-or-later
// MS-CFB sections 2.2 through 2.6. SaveVersionInfo uses a flat version 3
// document. No nested storages, object activation or class loading.
#include "compound.h"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <unistd.h>

namespace ra2::storage
{
namespace
{
constexpr Byte signature[] = {0xd0, 0xcf, 0x11, 0xe0, 0xa1, 0xb1, 0x1a, 0xe1};
constexpr U32 free_sector = 0xffffffffu, end = 0xfffffffeu, fat_id = 0xfffffffdu, difat_id = 0xfffffffcu;
constexpr U32 sector = 512, mini = 64, cutoff = 4096, entries = sector / 4, header_entries = 109;
constexpr U32 max_directory_sectors = (max_streams + 4) / 4;
constexpr U32 max_mini_bytes = max_streams * cutoff;
constexpr U32 count(std::size_t bytes, U32 unit) { return bytes / unit + (bytes % unit != 0); }
constexpr U32 ext_count(U32 nfat)
{
    return nfat > header_entries ? count(nfat - header_entries, entries - 1) : 0;
}
char16_t upper(char16_t c) { return c >= u'a' && c <= u'z' ? c - 32 : c; }
} // namespace

bool valid_name(const Name& name)
{
    if (name.empty() || name.size() > 31) return false;
    for (char16_t c : name)
        if (!c || c >= 128 || c == '/' || c == '\\' || c == ':' || c == '!') return false;
    return true;
}
bool NameLess::operator()(const Name& a, const Name& b) const
{
    // CFB compares UTF-16 length first. The game uses ASCII stream names,
    // including the leading 0x05 of the property stream.
    if (a.size() != b.size()) return a.size() < b.size();
    for (std::size_t i = 0; i < a.size(); ++i)
        if (upper(a[i]) != upper(b[i])) return upper(a[i]) < upper(b[i]);
    return false;
}

namespace
{
struct Reader {
    const Byte* file;
    std::size_t length;
    int fd;
    Byte scratch[sector];
    std::vector<U32> fat, mini_fat;
    std::vector<Byte> used, mini_used;
    Bytes root, directory;
    std::vector<Byte> visited;
    std::size_t remaining = max_data, stream_count = 0;
    Streams result;

    explicit Reader(const Bytes& data) : file(data.data()), length(data.size()), fd(-1) {}
    Reader(int source, std::size_t size) : file(nullptr), length(size), fd(source) {}

    // A preview needs the allocation tables, directory and small metadata
    // streams. Read only those sectors, even when CONTENTS spans many MiB.
    const Byte* block(U32 offset, Byte* buffer) const
    {
        if (file) return file + offset;
        U32 done = 0;
        while (done < sector) {
            const auto n = pread(fd, buffer + done, sector - done, offset + done);
            if (n < 0 && errno == EINTR) continue;
            require(n > 0);
            done += n;
        }
        return buffer;
    }
    const Byte* take(U32 n)
    {
        require(n < used.size() && !used[n]);
        used[n] = 1;
        return block(sector * (n + 1), scratch);
    }
    void read_fat(const Byte* h)
    {
        const U32 sectors = length / sector - 1;
        const U32 nfat = u32(h + 44), ndifat = u32(h + 72);
        require(nfat >= count(sectors, entries) && nfat <= sectors &&
                nfat <= count(max_file / sector, entries) && ndifat == ext_count(nfat));
        used.resize(sectors);
        std::vector<U32> blocks, extensions;
        auto collect = [&](const Byte* src, U32 capacity) {
            for (U32 i = 0; i < capacity && blocks.size() < nfat; ++i) {
                const U32 n = u32(src + 4 * i);
                require(n < sectors);
                blocks.push_back(n);
            }
        };
        collect(h + 76, header_entries);
        U32 next = u32(h + 68);
        for (U32 i = 0; i < ndifat; ++i) {
            const Byte* ext = take(next);
            extensions.push_back(next);
            collect(ext, entries - 1);
            next = u32(ext + sector - 4);
        }
        require(blocks.size() == nfat && (next == end || (!ndifat && next == free_sector)));
        for (U32 n : blocks) {
            const auto* data = take(n);
            for (U32 j = 0; j < entries && fat.size() < sectors; ++j)
                fat.push_back(u32(data + 4 * j));
        }
        for (U32 n : blocks)
            require(fat[n] == fat_id);
        for (U32 n : extensions)
            require(fat[n] == difat_id);
    }

    // Each sector can belong to exactly one chain. Reject both cycles and
    // aliases into another stream, the directory or an allocation table.
    Bytes chain(U32 id, U32 length, bool small_stream = false)
    {
        const U32 unit = small_stream ? mini : sector;
        const auto& table = small_stream ? mini_fat : fat;
        require(count(length, unit) <= table.size());
        Bytes data(length);
        for (U32 offset = 0; offset < length; offset += unit) {
            const Byte* src;
            if (small_stream) {
                require(id < mini_used.size() && !mini_used[id]);
                mini_used[id] = 1;
                src = root.data() + mini * id;
            } else
                src = take(id);
            std::memcpy(data.data() + offset, src, std::min(unit, length - offset));
            id = table[id];
        }
        require(id == end);
        return data;
    }

    Name read_name(const Byte* d)
    {
        const auto bytes = u16(d + 64);
        require(bytes >= 4 && bytes <= 64 && !(bytes % 2) && !u16(d + bytes - 2));
        Name name;
        for (int i = 0; i < bytes - 2; i += 2)
            name.push_back(u16(d + i));
        require(valid_name(name));
        return name;
    }
    void walk(U32 id, const Name* lower, const Name* upper)
    {
        if (id == free_sector) return;
        require(id < visited.size() && !visited[id] && stream_count < max_streams);
        ++stream_count;
        visited[id] = 1;
        const auto* d = directory.data() + id * 128;
        require(d[66] == 2 && d[67] <= 1 && u32(d + 76) == free_sector && u32(d + 124) == 0);
        Name name = read_name(d);
        require((!lower || NameLess{}(*lower, name)) && (!upper || NameLess{}(name, *upper)));
        const U32 size = u32(d + 120);
        require(size <= remaining);
        remaining -= size;
        if (file || metadata_stream(name, size)) {
            auto data = chain(u32(d + 116), size, size < cutoff);
            require(result.emplace(name, std::move(data)).second);
        }
        walk(u32(d + 68), lower, &name);
        walk(u32(d + 72), &name, upper);
    }
    Streams read()
    {
        require(length >= 3 * sector && length <= max_file && !(length % sector));
        Byte header[sector];
        const auto* h = block(0, header);
        require(!std::memcmp(h, signature, 8) && u16(h + 26) == 3 && u16(h + 28) == 0xfffe &&
                u16(h + 30) == 9 && u16(h + 32) == 6 && !u32(h + 40) && u32(h + 56) == cutoff);
        read_fat(h);
        U32 id = u32(h + 48);
        while (id != end) {
            require(directory.size() < max_directory_sectors * sector);
            const Byte* d = take(id);
            directory.insert(directory.end(), d, d + sector);
            id = fat[id];
        }
        require(!directory.empty());
        const auto* d = directory.data();
        // Wine's IStorage::CopyTo writes color 0 even for the root. The
        // root is not a sibling-tree node; both directory colors are safe.
        require(d[66] == 5 && d[67] <= 1 && read_name(d) == u"Root Entry" && u32(d + 68) == free_sector &&
                u32(d + 72) == free_sector && !u32(d + 124));
        const U32 root_size = u32(d + 120);
        require(root_size <= max_mini_bytes && !(root_size % mini));
        root = chain(u32(d + 116), root_size);
        const U32 nf = u32(h + 64);
        require(nf <= count(max_mini_bytes / mini, entries) && nf * entries >= root_size / mini);
        const Bytes mf = chain(u32(h + 60), nf * sector);
        for (std::size_t i = 0; i < mf.size(); i += 4)
            mini_fat.push_back(u32(mf.data() + i));
        mini_used.resize(root_size / mini);
        visited.resize(directory.size() / 128);
        visited[0] = 1;
        walk(u32(d + 76), nullptr, nullptr);
        for (std::size_t i = 1; i < visited.size(); ++i)
            require(visited[i] || !directory[128 * i + 66]);
        return std::move(result);
    }
};

void init_node(Byte* d, const Name& name, U32 first, U32 size, bool root = false)
{
    for (std::size_t i = 0; i < name.size(); ++i)
        put16(d + 2 * i, name[i]);
    put16(d + 64, (name.size() + 1) * 2);
    d[66] = root ? 5 : 2;
    d[67] = 1;
    put32(d + 68, free_sector);
    put32(d + 72, free_sector);
    put32(d + 76, free_sector);
    put32(d + 116, first);
    put32(d + 120, size);
}

// Build a balanced search tree over the already sorted directory. The
// deepest leaves are red to keep equal black height on non-perfect trees.
U32 tree(Byte* directory, U32 first, U32 last, U32 level, U32 deepest)
{
    if (first == last) return free_sector;
    const U32 mid = first + (last - first) / 2;
    Byte* node = directory + mid * 128;
    node[67] = (level == deepest && level > 0) ? 0 : 1;
    put32(node + 68, tree(directory, first, mid, level + 1, deepest));
    put32(node + 72, tree(directory, mid + 1, last, level + 1, deepest));
    return mid;
}

void link(Byte* table, U32 start, U32 blocks)
{
    for (U32 i = 0; i < blocks; ++i)
        put32(table + 4 * (start + i), i + 1 == blocks ? end : start + i + 1);
}
} // namespace

Streams decode_compound(const Bytes& file) { return Reader(file).read(); }
Streams read_compound_metadata(int fd, std::size_t size) { return Reader(fd, size).read(); }

Bytes encode_compound(const Streams& streams)
{
    require(streams.size() <= max_streams);
    U32 nmini = 0, nlarge = 0;
    std::size_t remaining = max_data;
    for (const auto& [name, data] : streams) {
        require(valid_name(name) && data.size() <= remaining);
        remaining -= data.size();
        if (data.size() < cutoff)
            nmini += count(data.size(), mini);
        else
            nlarge += count(data.size(), sector);
    }
    // The directory is first, followed by the root mini-stream, mini FAT,
    // ordinary streams, FAT and finally the extended DIFAT if needed.
    const U32 dirs = count(streams.size() + 1, 4), root_bytes = nmini * mini;
    const U32 root_blocks = count(root_bytes, sector), mf_blocks = count(nmini, entries);
    const U32 mf_start = dirs + root_blocks, data_start = mf_start + mf_blocks;
    const U32 fat_start = data_start + nlarge;
    U32 nfat = count(fat_start, entries);
    while (nfat != count(fat_start + nfat + ext_count(nfat), entries))
        nfat = count(fat_start + nfat + ext_count(nfat), entries);
    const U32 dif_start = fat_start + nfat, ndif = ext_count(nfat);
    const U32 total = dif_start + ndif;
    require(total + 1 <= max_file / sector);
    Bytes file((total + 1) * sector);
    auto block = [&](U32 n) { return file.data() + (1 + n) * sector; };
    auto* h = file.data();
    std::memcpy(h, signature, 8);
    put16(h + 24, 0x003e);
    put16(h + 26, 3);
    put16(h + 28, 0xfffe);
    put16(h + 30, 9);
    put16(h + 32, 6);
    put32(h + 44, nfat);
    put32(h + 48, 0);
    put32(h + 56, cutoff);
    put32(h + 60, mf_blocks ? mf_start : end);
    put32(h + 64, mf_blocks);
    put32(h + 68, ndif ? dif_start : end);
    put32(h + 72, ndif);
    for (U32 i = 0; i < header_entries; ++i)
        put32(h + 76 + 4 * i, i < nfat ? fat_start + i : free_sector);
    auto* fat = block(fat_start);
    auto* mf = block(mf_start);
    std::memset(fat, 0xff, sector * nfat);
    std::memset(mf, 0xff, sector * mf_blocks);
    for (U32 i = 0; i < nfat; ++i)
        put32(fat + 4 * (fat_start + i), fat_id);
    for (U32 i = 0; i < ndif; ++i) {
        put32(fat + 4 * (dif_start + i), difat_id);
        auto* ext = block(dif_start + i);
        for (U32 j = 0; j < entries - 1; ++j) {
            const U32 index = header_entries + i * (entries - 1) + j;
            put32(ext + 4 * j, index < nfat ? fat_start + index : free_sector);
        }
        put32(ext + sector - 4, i + 1 == ndif ? end : dif_start + i + 1);
    }
    link(fat, 0, dirs);
    link(fat, dirs, root_blocks);
    link(fat, mf_start, mf_blocks);
    auto* directory = block(0);
    init_node(directory, u"Root Entry", root_blocks ? dirs : end, root_bytes, true);
    U32 id = 1, mini_pos = 0, pos = data_start;
    for (const auto& [name, data] : streams) {
        const U32 size = data.size();
        const bool use_mini = size < cutoff;
        U32& index = use_mini ? mini_pos : pos;
        init_node(directory + 128 * id++, name, size ? index : end, size);
        if (!size) continue;
        const U32 blocks = count(size, use_mini ? mini : sector);
        link(use_mini ? mf : fat, index, blocks);
        std::memcpy(use_mini ? block(dirs) + mini * index : block(index), data.data(), size);
        index += blocks;
    }
    U32 deepest = 0;
    for (std::size_t n = streams.size(); n > 1; n /= 2)
        ++deepest;
    put32(directory + 76, tree(directory, 1, id, 0, deepest));
    return file;
}
} // namespace ra2::storage
