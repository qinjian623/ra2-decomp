// SPDX-License-Identifier: GPL-3.0-or-later
#include "steam_folders.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <string>
#include <strings.h>

namespace ra2::game {
namespace {
namespace fs = std::filesystem;
using Folders = std::vector<fs::path>;

// The two Steam indexes use the quoted subset of Valve KeyValues. Match
// the full key path so nested AppState metadata cannot select a directory.
using Keys = std::vector<std::string>;
template<class Visit>
bool read_index(const fs::path& file, const char* root, Visit visit)
{
    std::error_code ec;
    if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > 8*1024*1024) return false;
    std::ifstream in(file);
    if (!in) return false;
    if (in.peek() == 0xef && (in.get() != 0xef || in.get() != 0xbb || in.get() != 0xbf)) return false;
    auto next = [&]() {
        while ((in >> std::ws).peek() == '/') {
            in.get();
            if (in.get() != '/') return -2;
            in.ignore(8*1024*1024, '\n');
        }
        return in.peek();
    };
    std::string key, value;
    if (next() != '"' || !(in >> std::quoted(key)) || key.find('\0') != key.npos ||
        strcasecmp(key.c_str(),root) ||
        next() != '{') return false;
    in.get();
    Keys parents;
    for (;;) {
        const auto token = next();
        if (token == '}') {
            in.get();
            if (parents.empty()) return next() == EOF && in.eof();
            parents.pop_back();
            continue;
        }
        if (token != '"' || !(in >> std::quoted(key)) || key.find('\0') != key.npos) return false;
        const auto type = next();
        if (type == '{') {
            if (parents.size() >= 32) return false;
            in.get();
            parents.push_back(key);
        } else {
            if (type != '"' || !(in >> std::quoted(value)) || value.find_first_of("\r\n\0",0,3) != value.npos)
                return false;
            visit(parents,key,value);
        }
    }
}

void append(Folders& dirs, const fs::path& path)
{
    if (!path.is_absolute()) return;
    std::error_code ec;
    const auto dir = fs::canonical(path,ec);
    if (!ec && fs::is_directory(dir,ec) && dir.native().find_first_of("\r\n") == std::string::npos &&
        std::find(dirs.begin(), dirs.end(), dir) == dirs.end())
        dirs.push_back(dir);
}

void libraries(Folders& result, const fs::path& file)
{
    auto number = [](const std::string& s) {
        return !s.empty() && s.find_first_not_of("0123456789") == s.npos;
    };
    Folders paths;
    const bool valid = read_index(file,"libraryfolders",[&](const Keys& parents, const auto& key, const auto& value) {
        if ((parents.empty() && number(key)) ||
            (parents.size() == 1 && number(parents.front()) && !strcasecmp(key.c_str(),"path")))
            paths.emplace_back(value);
    });
    if (!valid) return;
    for (const auto& path : paths) append(result,path);
}
} // namespace

std::vector<std::filesystem::path> steam_folders()
{
    Folders clients;
    if (const char* data = std::getenv("XDG_DATA_HOME")) append(clients,fs::path(data)/"Steam");
    if (const char* home = std::getenv("HOME")) {
#ifdef __APPLE__
        append(clients,fs::path(home)/"Library/Application Support/Steam");
#endif
        for (const char* name : {".local/share/Steam", ".steam/steam", ".steam/root",
                                  ".steam/debian-installation", "snap/steam/common/.local/share/Steam",
                                  ".var/app/com.valvesoftware.Steam/.local/share/Steam"})
            append(clients,fs::path(home)/name);
    }
    auto roots = clients;
    for (const auto& root : clients) {
        libraries(roots,root/"steamapps/libraryfolders.vdf");
        libraries(roots,root/"config/libraryfolders.vdf");
    }
    Folders games;
    for (const auto& root : roots) {
        const auto apps = root/"steamapps";
        std::string id, dir;
        const bool valid = read_index(apps/"appmanifest_2229850.acf","AppState",
            [&](const Keys& parents, const auto& key, const auto& value) {
                if (!parents.empty()) return;
                if (!strcasecmp(key.c_str(),"appid")) id = value;
                if (!strcasecmp(key.c_str(),"installdir")) dir = value;
            });
        if (valid && id == "2229850" && !dir.empty() && dir != "." && dir != ".." &&
            dir.find_first_of("/\\") == dir.npos) append(games,apps/"common"/dir);
    }
    return games;
}
} // namespace ra2::game
