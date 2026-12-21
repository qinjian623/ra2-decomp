// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace ra2
{
std::uint32_t mix_name_id(std::string_view name);

// An unencrypted MIX index with file-backed entries. Nested archives share the
// descriptor, so opening one doesn't copy its data or require the parent to live.
class MixArchive
{
  public:
    explicit MixArchive(const std::filesystem::path &path);
    bool contains(std::string_view name) const;
    // The original MixFileClass uses signed shorts, signed offsets and
    // binary search by signed ID. The standalone preview is more permissive.
    bool engine_compatible() const { return compatible_; }
    std::size_t count() const { return entries_.size(); }
    MixArchive open(std::string_view name) const;
    static constexpr std::size_t default_limit = 64 * 1024 * 1024;
    std::vector<std::uint8_t> read(std::string_view name, std::size_t limit = default_limit) const;

  private:
    struct File;
    struct Entry {
        std::uint32_t id, offset, size;
    };
    MixArchive(std::shared_ptr<const File> file, std::uint64_t start, std::uint64_t length);
    void parse(std::uint64_t start, std::uint64_t length);
    const Entry *find(std::string_view name) const;
    const Entry &require(std::string_view name) const;

    std::shared_ptr<const File> file_;
    std::uint64_t data_start_;
    bool compatible_ = false;
    std::vector<Entry> entries_;
};

// Example: "ra2.mix:local.mix:rules.ini". All but the last component are archives.
std::vector<std::uint8_t> read_mix_asset(std::string_view path,
                                         std::size_t limit = MixArchive::default_limit);
} // namespace ra2
