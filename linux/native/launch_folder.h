// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include "../files/file_path.h"
#include "../files/installed_release.h"
#include "steam_folders.h"

namespace ra2::game {
enum class InstallResult { missing, selected, error };

// Only the explicit --game-dir / --original-menu paths also support disc
// installations. A lone RA2MD.MIX must not hide a usable Steam library.
inline InstallResult try_installation(const std::filesystem::path& path)
{
    const auto before = files::game_root();
    if (!files::set_root(path.c_str())) return InstallResult::missing;
    if (files::InstalledRelease{}.steam()) return InstallResult::selected;
    // set_root also changes the process working directory. Don't leave the
    // file picker or tools in an unrelated library after a rejected match.
    if (files::set_root(before.c_str())) return InstallResult::missing;
    std::perror("ra2: cannot restore the starting folder");
    return InstallResult::error;
}

inline InstallResult find_installation(const std::filesystem::path& startup)
{
    namespace fs = std::filesystem;
    // init_menu_directory has already selected the user's previous choice,
    // or left us in the launch directory if it could no longer be opened.
    if (files::InstalledRelease{}.steam()) return InstallResult::selected;
    if (startup != files::game_root()) {
        auto result = try_installation(startup);
        if (result != InstallResult::missing) return result;
    }

    // The portable launcher runs the bundled ld-linux.so.2. /proc/self/exe
    // then identifies the loader, while run.sh exports its own absolute path.
    fs::path app;
    if (const char* runner = std::getenv("RA2_TRIAL_RUNNER"); runner && *runner) {
        app = fs::path(runner).parent_path().parent_path().parent_path();
    } else {
        std::error_code error;
        app = fs::read_symlink("/proc/self/exe", error).parent_path();
    }
    for (const auto& dir : {app, startup}) {
        if (!dir.is_absolute()) continue;
        auto result = try_installation(dir / "GameData");
        if (result != InstallResult::missing) return result;
        if (app == startup) break;
    }
    for (const auto& dir : steam_folders()) {
        auto result = try_installation(dir);
        if (result != InstallResult::missing) return result;
    }
    return InstallResult::missing;
}
} // namespace ra2::game
