// SPDX-License-Identifier: GPL-3.0-or-later
#include "find_game.h"
#include "file_path.h"
#include "installed_release.h"
#include "settings.h"
#include "steam_folders.h"
#include <cstdio>
#include <cstdlib>

namespace ra2::mac {
namespace fs = std::filesystem;
namespace {
// The normal engine check verifies the version and the required archives.
// It has to release its temporary selection before the game claims it.
bool use(const fs::path& path)
{
    if (!path.is_absolute() || !files::set_root(path.c_str())) return false;
    files::InstalledRelease release;
    return release.steam();
}

bool automatic(fs::path resources)
{
    if (resources.filename().empty()) resources = resources.parent_path();
    if (use(resources / "GameData")) return true;

    game::init_menu_directory(true);
    if (use(files::game_root())) return true;

    // Only look beside an actual application, never three directories
    // above a standalone build or in the shell's working directory.
    const auto contents = resources.parent_path();
    const auto app = contents.parent_path();
    if (resources.filename() == "Resources" && contents.filename() == "Contents" &&
        app.extension() == ".app" && use(app.parent_path() / "GameData")) return true;
    if (const auto* home = std::getenv("HOME")) {
        if (use(fs::path(home) / "Library/Application Support/RA2 Native/GameData")) return true;
    }
    for (const auto& folder : game::steam_folders()) {
        if (use(folder)) return true;
    }
    return false;
}
} // namespace

Selection find_game(const fs::path& resources, Picker picker, bool force_picker)
{
    if (!force_picker && automatic(resources)) return Selection::ready;
    if (!picker) return Selection::missing;
    for (bool retry = false; ; retry = true) {
        const auto selected = picker(retry);
        if (selected.empty()) return Selection::cancelled;
        if (!use(selected) && !use(selected / "GameData") &&
            !use(selected / "Contents/Resources/GameData")) continue;
        // The same registry entry as the native folder selector. Never
        // remember an inferred path, a cancelled selection or a CLI override.
        auto result = game::change_menu_directory(files::game_root());
        if (result == game::FolderResult::unavailable) continue;
        if (result == game::FolderResult::temporary)
            std::fputs("RA2: could not remember this game folder. Using it for this session.\n",stderr);
        return Selection::ready;
    }
}
}
