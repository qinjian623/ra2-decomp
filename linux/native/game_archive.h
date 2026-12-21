// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "../map/tiles/tiles.h"

class MixFileClass;
class CCINIClass;

namespace ra2::game {
using Bytes = std::vector<std::uint8_t>;

// Mount archives in the same list and priority order used by CCFileClass.
// The engine owns global file lookup state. Use one scope on the game thread.
class Packages {
public:
    Packages();
    ~Packages();
    Packages(const Packages&) = delete;
    Packages& operator=(const Packages&) = delete;
    int mount(const char* name);
    bool optional(const char* name);
    void mount_core();
    void mount_images()
    {
        optional("CAMEOMD.MIX");
        optional("CAMEO.MIX");
        for (const auto& name : tiles::theater_archives("TEMPERATE")) optional(name.c_str());
    }
    int mount_disks(const char* base);
    void mount_movies();
    void mount_maps();
    bool mount_themes();
    bool contains(const char* name) const;
    Bytes member(const char* name, int limit) const;

private:
    int previous_disk;
    std::vector<std::unique_ptr<MixFileClass>> packages;
};

Bytes read_resource(const char* name, int limit);
unsigned validate_csf(const Bytes& bytes);
Bytes read_map(const char* name);
// For map packets the section belongs to this archive, even when a loose
// packet or another mounted MIX lists a map with the same name.
using PacketEntry = std::function<void(const std::string& file, const CCINIClass&, const char* section)>;
std::vector<std::string> map_members(const std::string& path, const PacketEntry& visit = {});
} // namespace ra2::game
