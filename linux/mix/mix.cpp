// SPDX-License-Identifier: GPL-3.0-or-later
#include "mix.h"
#include "crc.h"
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

namespace ra2
{
namespace
{
std::uint16_t word(const std::uint8_t *p) { return p[0] | (p[1] << 8); }
std::uint32_t dword(const std::uint8_t *p) { return word(p) | (std::uint32_t(word(p + 2)) << 16); }
} // namespace

std::uint32_t mix_name_id(std::string_view name)
{
    if (name.empty() || name.size() >= 260 || name.find('\0') != std::string_view::npos)
        throw std::invalid_argument("Invalid MIX entry name");
    std::string upper(name);
    for (char &c : upper)
        if ('a' <= c && c <= 'z')
            c -= 'a' - 'A';
    // Same uppercasing and final partial-block padding as MixFileClass::Offset.
    return CRCEngine{}(upper.data(), static_cast<int>(upper.size()));
}

struct MixArchive::File {
    int fd;
    explicit File(const std::filesystem::path &path)
    {
        if (path.native().find('\0') != std::string::npos)
            throw std::invalid_argument("Invalid MIX archive path");
        fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0)
            throw std::system_error(errno, std::generic_category(), path.string());
    }
    File(const File &) = delete;
    ~File() { ::close(fd); }

    void read(std::uint64_t start, std::uint8_t *out, std::size_t size) const
    {
        while (size) {
            auto n = ::pread(fd, out, size, static_cast<off_t>(start));
            if (n < 0) {
                if (errno == EINTR)
                    continue;
                throw std::system_error(errno, std::generic_category(), "Reading MIX archive");
            }
            if (!n)
                throw std::runtime_error("Truncated MIX archive");
            size -= n;
            out += n;
            start += n;
        }
    }
};

MixArchive::MixArchive(const std::filesystem::path &path) : file_(std::make_shared<File>(path))
{
    struct stat st{};
    if (::fstat(file_->fd, &st) != 0)
        throw std::system_error(errno, std::generic_category(), path.string());
    if (!S_ISREG(st.st_mode))
        throw std::invalid_argument("Expected a regular MIX file");
    parse(0, st.st_size);
}

MixArchive::MixArchive(std::shared_ptr<const File> file, std::uint64_t start, std::uint64_t length)
    : file_(std::move(file))
{
    parse(start, length);
}

void MixArchive::parse(std::uint64_t start, std::uint64_t length)
{
    // Never let a nested index read through the end of its parent entry.
    auto take = [&](std::uint8_t *out, std::size_t size) {
        if (size > length)
            throw std::runtime_error("Truncated MIX header or directory");
        file_->read(start, out, size);
        start += size;
        length -= size;
    };
    std::uint8_t header[6];
    take(header, 4);
    std::uint16_t flags = 0;
    if (word(header) == 0) {
        flags = word(header + 2);
        if (flags & 2)
            throw std::runtime_error("Encrypted MIX archives are not supported");
        if (flags & ~3)
            throw std::runtime_error("Unknown MIX header flags");
        take(header, 6);
    } else {
        take(header + 4, 2);
    }
    const auto count = word(header);
    const auto data_size = dword(header + 2);
    std::vector<std::uint8_t> index(12U * count);
    take(index.data(), index.size());
    // Like the game's random-access reader, we do not read the whole archive
    // to verify its optional digest. Its 20 bytes are outside the data area.
    if (data_size > length || ((flags & 1) && length - data_size < 20))
        throw std::runtime_error("Truncated MIX payload or digest");
    data_start_ = start;
    entries_.reserve(count);
    for (unsigned i = 0; i < count; ++i) {
        const auto *p = index.data() + 12 * i;
        Entry entry{dword(p), dword(p + 4), dword(p + 8)};
        if (entry.offset > data_size || entry.size > data_size - entry.offset)
            throw std::runtime_error("Entry outside MIX payload");
        entries_.push_back(entry);
    }
    compatible_ = count != 0 && count <= INT16_MAX && start + data_size <= INT32_MAX &&
        std::is_sorted(entries_.begin(), entries_.end(), [](auto& a, auto& b) {
            return std::int32_t(a.id) < std::int32_t(b.id);
        });
    // On disk the original engine sorts IDs as signed integers. Sorting
    // explicitly also accepts editors that write unsigned or unsorted IDs.
    std::sort(entries_.begin(), entries_.end(), [](auto &a, auto &b) { return a.id < b.id; });
    for (std::size_t i = 1; i < entries_.size(); ++i)
        if (entries_[i - 1].id == entries_[i].id)
            throw std::runtime_error("Duplicate MIX entry ID");
}

const MixArchive::Entry *MixArchive::find(std::string_view name) const
{
    const auto id = mix_name_id(name);
    auto it = std::lower_bound(entries_.begin(), entries_.end(), id,
                               [](const Entry &entry, auto key) { return entry.id < key; });
    return it != entries_.end() && it->id == id ? &*it : nullptr;
}

const MixArchive::Entry &MixArchive::require(std::string_view name) const
{
    if (auto *entry = find(name))
        return *entry;
    throw std::runtime_error("MIX entry not found: " + std::string(name));
}

bool MixArchive::contains(std::string_view name) const { return find(name) != nullptr; }

MixArchive MixArchive::open(std::string_view name) const
{
    const auto &entry = require(name);
    return MixArchive(file_, data_start_ + entry.offset, entry.size);
}

std::vector<std::uint8_t> MixArchive::read(std::string_view name, std::size_t limit) const
{
    const auto &entry = require(name);
    if (entry.size > limit)
        throw std::length_error("MIX entry exceeds read limit");
    std::vector<std::uint8_t> data(entry.size);
    file_->read(data_start_ + entry.offset, data.data(), data.size());
    return data;
}

std::vector<std::uint8_t> read_mix_asset(std::string_view path, std::size_t limit)
{
    const auto first = path.find(':');
    if (first == 0 || first == path.npos || std::count(path.begin(), path.end(), ':') > 8)
        throw std::invalid_argument("Expected archive.mix:entry (up to eight archives)");
    MixArchive archive{std::filesystem::path(path.substr(0, first))};
    path.remove_prefix(first + 1);
    for (;;) {
        auto pos = path.find(':');
        if (pos == path.npos)
            return archive.read(path, limit);
        archive = archive.open(path.substr(0, pos));
        path.remove_prefix(pos + 1);
    }
}
} // namespace ra2
