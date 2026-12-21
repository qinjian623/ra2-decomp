// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <string>
#include <vector>

namespace ra2::game {
class Packages;
enum class FileKind { none, field, scenario, campaign, replay, save, folder, movie, model, image, art_profile };
struct Entry {
    std::string path;
    std::string label;
    FileKind original = FileKind::none; // External file required to resume this save.
    std::string briefing{}; // Localized mission text, independent of the mounted language archive.
};
using Entries = std::vector<Entry>;

// Use on the main thread, outside a running game. The caller mounts the
// language and base archives. No gameplay settings or files are written.
Entries game_files();
int list_resources();
Entries maps(Packages& packages);
// Here Entry::path is a campaign ID, not a scenario filename.
Entries installed_campaigns(Packages& packages);
Entries modes();
Entries movies(Packages& packages);
Entries models();
Entries images(Packages& packages);
Entries saves();
Entries replays();
Entries custom_campaigns();
int list_content();
} // namespace ra2::game
