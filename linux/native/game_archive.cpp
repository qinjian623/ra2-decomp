// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_archive.h"
#include <SDL3/SDL_process.h>
#include <cstdlib>
#include <sstream>
#include "mix.h"
#include "file_path.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "always.h"
#include "_pk.h"
#include "cd.h"
#include "ccfile.h"
#include "ccini.h"
#include "csf.h"
#include "mixfile.h"
#include "xstraw.h"

void Init_Keys();

namespace ra2::game {
Bytes read_resource(const char* name, int limit)
{
    CCFileClass file(name);
    if (!file.Is_Available() || !file.Open()) throw std::runtime_error("not found");
    const int length = file.Size();
    if (length <= 0 || length > limit) throw std::runtime_error("invalid file size");
    Bytes data(length);
    if (file.Read(data.data(), length) != length) throw std::runtime_error("short read");
    file.Close();
    return data;
}

// Keep the original reader away from unchecked variable-length fields. The
// on-disk CSF representation and the Linux i386 target are little endian.
unsigned validate_csf(const Bytes& bytes)
{
    std::size_t at = 0;
    auto take = [&](size_t n) {
        if (n > bytes.size() - at) throw std::runtime_error("truncated CSF");
        const auto p = bytes.data() + at;
        at += n;
        return p;
    };
    auto number = [&]() {
        std::uint32_t value;
        std::memcpy(&value, take(4), 4);
        return value;
    };
    if (number() != CSF_SIGNATURE) throw std::runtime_error("bad CSF signature");
    number(); // version
    const auto labels = number(), values = number();
    if (!labels || !values || labels > 200000 || values > 200000)
        throw std::runtime_error("invalid CSF counts");
    take(8); // unused word and language
    unsigned total = 0;
    for (unsigned i = 0; i < labels; ++i) {
        if (number() != CSF_LABEL_SIGNATURE) throw std::runtime_error("bad CSF label");
        const auto count = number(), length = number();
        if (!count || !length || length >= sizeof(CSFLabel::Name) || count > values-total ||
            std::memchr(take(length), 0, length)) throw std::runtime_error("invalid CSF label length/count");
        total += count;
        for (unsigned j = 0; j < count; ++j) {
            const auto tag = number(), n = number();
            if ((tag != CSF_VALUE_SIGNATURE && tag != CSF_EXVALUE_SIGNATURE) || n >= 8192)
                throw std::runtime_error("invalid CSF text");
            take(n * 2);
            if (tag == CSF_EXVALUE_SIGNATURE) {
                auto size = number();
                if (size >= 4096) throw std::runtime_error("invalid CSF extra data");
                take(size);
            }
        }
    }
    if (total != values || at != bytes.size()) throw std::runtime_error("inconsistent CSF counts");
    return labels;
}

Packages::Packages() : previous_disk(CD::Get_Required_Disk())
{
    CD::Set_Required_Disk(DISK_LOCAL);
    Init_Keys();
}

Packages::~Packages()
{
    // Remove nested MIX files before their parent.
    while (!packages.empty()) packages.pop_back();
    CD::Set_Required_Disk(static_cast<DiskID>(previous_disk));
}

int Packages::mount(const char* name)
{
    if (!name || !*name || std::strlen(name) >= _MAX_PATH)
        throw std::invalid_argument("invalid game archive name");
    CCFileClass file(name);
    if (!file.Is_Available() || !file.Open()) throw std::runtime_error("not found");
    const auto length = file.Size();
    unsigned char first[4]{};
    if (file.Read(first, sizeof(first)) != sizeof(first))
        throw std::runtime_error("Truncated MIX header");
    file.Close();
    const bool protected_index = !first[0] && !first[1] && (first[2] & 2);
    if (length < 6 || (protected_index && length < 10))
        throw std::runtime_error(protected_index ? "Encrypted MIX header is truncated" : "Truncated MIX header");

    auto archive = std::make_unique<MixFileClass>(name, &FastKey);
    const int entries = archive->Entry_Count();
    if (!entries)
        throw std::runtime_error("Truncated MIX or invalid directory, order or file size");
    packages.push_back(std::move(archive));
    return entries;
}

bool Packages::optional(const char* name)
{
    for (auto& item : packages)
        if (!strcasecmp(item->Filename, name)) return true;
    if (!CCFileClass(name).Is_Available(0)) return false;
    try {
        return mount(name) > 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ra2: skipping %s: %s\n", name, e.what());
        return false;
    }
}

void Packages::mount_core()
{
    // CCFileClass returns the first match. Keep the launcher's language
    // files and the engine's expansion files ahead of the base archives.
    optional("LANGMD.MIX");
    optional("LANGUAGE.MIX");
    for (int i = 99; i >= 0; --i) {
        char name[20];
        std::snprintf(name, sizeof(name), "EXPANDMD%02d.MIX", i);
        if (RawFileClass(name).Is_Available()) optional(name);
    }
    for (auto name : {"RA2MD.MIX", "RA2.MIX", "CACHEMD.MIX", "CACHE.MIX",
                      "LOCALMD.MIX", "LOCAL.MIX", "NTRLMD.MIX", "NEUTRAL.MIX",
                      "CONQMD.MIX", "CONQUER.MIX", "GENERMD.MIX", "GENERIC.MIX",
                      "ISOGENMD.MIX", "ISOGEN.MIX"})
        optional(name);
}

int Packages::mount_disks(const char* base)
{
    int count = 0;
    for (auto dir : {"", "MIXFILES/"}) {
        for (int i = 0; i <= 3; ++i) {
            char name[48];
            std::snprintf(name, sizeof(name), "%s%s%02d.MIX", dir, base, i);
            if (optional(name)) ++count;
        }
    }
    return count;
}

void Packages::mount_movies()
{
    mount_disks("MOVMD");
    mount_disks("MOVIES");
}

void Packages::mount_maps()
{
    mount_disks("MAPSMD");
    mount_disks("MAPS");
    optional("MULTIMD.MIX");
    optional("MULTI.MIX");
}

bool Packages::mount_themes()
{
    // The MD catalog may also reference songs in the classic pack. Mount
    // both, with MD first for shared names and one copy of each archive.
    const bool md = optional("THEMEMD.MIX") || optional("MIXFILES/THEMEMD.MIX");
    const bool classic = optional("THEME.MIX") || optional("MIXFILES/THEME.MIX");
    return md || classic;
}

bool Packages::contains(const char* name) const
{
    int start = 0, length = 0;
    return !packages.empty() && packages.back()->Member_Offset(int(mix_name_id(name)), start, length);
}

Bytes Packages::member(const char* name, int limit) const
{
    int start = 0, length = 0;
    if (packages.empty() || !packages.back()->Member_Offset(int(mix_name_id(name)), start, length))
        throw std::runtime_error(std::string("MIX entry not found: ") + name);
    if (length <= 0 || length > limit)
        throw std::invalid_argument("invalid map package entry size");
    // Read the exact entry selected by the game's directory. A loose file
    // with the same name must not replace a user-selected map from a YRO.
    CCFileClass file(packages.back()->Filename);
    if (!file.Open() || file.Seek(start, SEEK_SET) != start)
        throw std::runtime_error("cannot seek to game archive entry");
    Bytes data(length);
    if (file.Read(data.data(), length) != length)
        throw std::runtime_error("cannot read game archive entry");
    return data;
}

namespace {
bool extension(const std::string& path, const char* suffix)
{
    return !strcasecmp(std::filesystem::path(path).extension().c_str(), suffix);
}

// Read only the selected ZIP entry through Python's standard library.
// No names from a downloaded archive are used as destination paths.
Bytes zip_data(const std::string& path, const char* name = nullptr)
{
    const char* reader = std::getenv("RA2_ZIP_READER");
    if (!reader || !*reader) reader = RA2_ZIP_READER;
    const char* command[] = {"python3", "-I", "-B", reader, name ? "read" : "list", path.c_str(), name, nullptr};
    auto* child = SDL_CreateProcess(command, true);
    if (!child) throw std::runtime_error("cannot start ZIP reader");
    int status = -1;
    size_t length = 0;
    std::unique_ptr<void, decltype(&SDL_free)> raw(SDL_ReadProcess(child, &length, &status), SDL_free);
    SDL_DestroyProcess(child);
    if (status || length > MixArchive::default_limit || (!raw && length))
        throw std::runtime_error("cannot read maps from ZIP file");
    if (!length) return {};
    const auto* data = static_cast<const std::uint8_t*>(raw.get());
    return {data, data + length};
}

std::vector<std::string> zip_names(const std::string& path)
{
    const auto data = zip_data(path);
    std::vector<std::string> result;
    std::istringstream list(std::string(data.begin(), data.end()));
    for (std::string line; std::getline(list, line);)
        if (!line.empty()) result.push_back(std::move(line));
    return result;
}

Bytes loose_map(const char* name)
{
    std::ifstream stream(name, std::ios::binary | std::ios::ate);
    auto size = stream.tellg();
    if (size <= 0 || size > std::streamoff(MixArchive::default_limit))
        throw std::invalid_argument("invalid map file length");
    Bytes data(static_cast<std::size_t>(size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(data.data()), size))
        throw std::runtime_error("cannot read map");
    return data;
}

// Keep the chosen map packet available to the normal game reader. It
// reopens the file by name when seeking to the selected map.
class MapPacket {
    std::unique_ptr<files::FileAlias> memory;
    Packages package;

    void mount_bytes(const Bytes& bytes)
    {
        memory = std::make_unique<files::FileAlias>(bytes.data(), bytes.size());
        package.mount(memory->name());
    }

public:
    explicit MapPacket(const Bytes& bytes) { mount_bytes(bytes); }
    explicit MapPacket(const std::string& path)
    {
        if (path.size() < _MAX_PATH && CCFileClass(path.c_str()).Is_Available(0)) {
            package.mount(path.c_str());
        } else {
            // A packet chosen outside --game-dir must not change the root
            // used for the rest of the installation.
            if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("cannot open map packet");
            mount_bytes(loose_map(path.c_str()));
        }
    }
    bool contains(const std::string& name) const { return package.contains(name.c_str()); }
    Bytes read(const std::string& name, int limit = MixArchive::default_limit) const
    {
        return package.member(name.c_str(), limit);
    }
};

template<class Archive>
std::vector<std::string> packet_names(const Archive& file, const std::string& path,
                                      bool require_packet = false, const PacketEntry& visit = {})
{
    // Look in this file only. A packet or map of the same name in a
    // mounted game archive must not change the contents of the picker.
    std::vector<std::string> names;
    bool found = false;
    const auto packet = std::filesystem::path(path).stem().string() + ".PKT";
    for (const auto& key : {packet, std::string("MISSIONSMD.PKT"), std::string("MISSIONS.PKT")}) {
        if (!file.contains(key)) continue;
        found = true;
        auto data = file.read(key, 1024 * 1024);
        if (data.empty()) continue;
        BufferStraw input(data.data(), static_cast<int>(data.size()));
        CCINIClass ini;
        if (!ini.Load(input, false)) continue;
        const int entries = ini.Entry_Count("MultiMaps");
        for (int i = 0; i < entries; ++i) {
            char base[_MAX_PATH]{};
            const auto* index = ini.Get_Entry("MultiMaps", i);
            if (!index || !ini.Get_String("MultiMaps", index, "", base, sizeof(base))) continue;
            std::string member = std::string(base) + ".MAP";
            if (member.size() >= _MAX_PATH || member.find_first_of(":/\\\t\r\n") != member.npos ||
                !file.contains(member)) continue;
            if (std::none_of(names.begin(), names.end(), [&](const auto& name) {
                    return !strcasecmp(name.c_str(), member.c_str());
                })) {
                if (visit) visit(member, ini, base);
                names.push_back(std::move(member));
            }
        }
        if (!names.empty()) break;
    }
    if (!found && require_packet) throw std::runtime_error("MIX entry not found: " + packet);
    return names;
}

Bytes first_map(const MapPacket& packet, const std::string& path)
{
    const auto maps = packet_names(packet, path, true);
    if (maps.empty()) throw std::runtime_error("no MultiMaps entries in map packet");
    return packet.read(maps.front());
}

Bytes read_zip_map(const std::string& path, const char* requested)
{
    std::string entry;
    if (!requested) {
        auto names = zip_names(path);
        if (names.empty()) throw std::runtime_error("no maps in ZIP file");
        entry = std::move(names.front());
    } else {
        entry = requested;
    }
    const auto colon = entry.find(':');
    const std::string leaf = entry.substr(0, colon);
    if (leaf.empty()) throw std::invalid_argument("missing map name in ZIP file");
    if (!extension(leaf, ".mmx") && !extension(leaf, ".yro")) {
        if (colon != entry.npos) throw std::invalid_argument("expected a YRO or MMX inside ZIP file");
        return zip_data(path, leaf.c_str());
    }
    MapPacket package(zip_data(path, leaf.c_str()));
    if (colon == entry.npos) return first_map(package, leaf);
    const auto map = entry.substr(colon + 1);
    if (map.find_first_of(":/\\\t\r\n") != map.npos ||
        !(extension(map, ".map") || extension(map, ".mpr") || extension(map, ".yrm")))
        throw std::invalid_argument("invalid map name in ZIP map packet");
    return package.read(map);
}
} // namespace

// Match only the local filename. ZIP, MIX and packet readers resolve
// their own member names, including nested references.
static std::string local_reference(const std::string& name)
{
    const auto colon = name.find(':');
    const auto file = files::selected_spelling(name.substr(0, colon));
    return colon == name.npos ? file : file + name.substr(colon);
}

std::vector<std::string> map_members(const std::string& reference, const PacketEntry& visit)
{
    try {
        const auto path = local_reference(reference);
        const auto colon = path.find(':');
        const auto outer = path.substr(0, colon);
        if (extension(outer, ".yro") || extension(outer, ".mmx"))
            return packet_names(MapPacket(path), path, false, visit);
        if (!extension(outer, ".zip")) return packet_names(MixArchive(path), path, false, visit);
        if (colon == path.npos) return zip_names(path);
        const auto name = path.substr(colon + 1);
        if (extension(name, ".yro") || extension(name, ".mmx"))
            return packet_names(MapPacket(zip_data(outer, name.c_str())), name, false, visit);
    } catch (const std::exception&) {
        // Packages without a readable index still accept a typed member name.
    }
    return {};
}

namespace {
Bytes read_map_package(const std::string& path, const char* requested)
{
    MapPacket packet(path);
    if (requested) {
        const std::string name(requested);
        if (name.empty() || name.size() >= _MAX_PATH || name.find_first_of(":/\\") != name.npos)
            throw std::invalid_argument("invalid map name in package");
        return packet.read(name);
    }
    return first_map(packet, path);
}
} // namespace

Bytes read_map(const char* name)
{
    if (!name || !*name)
        throw std::invalid_argument("missing map filename");
    const auto reference = local_reference(name);
    name = reference.c_str();
    const char* separator = std::strchr(name, ':');
    const std::string path(name, separator ? std::size_t(separator - name) : std::strlen(name));
    const auto ext = std::filesystem::path(path).extension();
    if (!strcasecmp(ext.c_str(), ".zip"))
        return read_zip_map(path, separator ? separator + 1 : nullptr);
    if (!strcasecmp(ext.c_str(), ".yro") || !strcasecmp(ext.c_str(), ".mmx"))
        return read_map_package(path, separator ? separator + 1 : nullptr);
    if (separator)
        return read_mix_asset(name);
    if (!std::filesystem::is_regular_file(name)) {
        if (path.size() < _MAX_PATH && path.find_first_of("/\\") == std::string::npos) {
            Packages packages;
            packages.mount_core();
            packages.mount_maps();
            CCFileClass source(name);
            if (source.Is_Available(0) && source.Open()) {
                int length = source.Size();
                if (length <= 0 || length > int(MixArchive::default_limit))
                    throw std::invalid_argument("invalid map file length");
                Bytes data(length);
                if (source.Read(data.data(), length) != length)
                    throw std::runtime_error("cannot read map");
                return data;
            }
        }
        throw std::runtime_error(std::string("cannot open ") + name);
    }
    return loose_map(name);
}
} // namespace ra2::game
