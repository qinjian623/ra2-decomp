// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <string>
#include <string_view>

namespace ra2::files
{
// Anchor engine paths to its data directory before opening game files. Native
// command line tools can still read an explicit absolute path without a root.
bool set_root(const char *directory);
bool ensure_root();
std::string game_root();

// Redirect only root-level .sav files to an existing absolute directory.
// Passing nullptr restores the normal game folder. Never changes the cwd.
bool set_save_directory(const char *directory);
// Keep RA2MD.INI and KeyboardMD.ini for the original dialogs in the user's profile.
bool set_config_directory(const char *directory);
bool is_save_name(std::string_view leaf);

// For a selected local file or folder. Keep the caller's original name
// when no unique spelling exists, including names found only inside a MIX.
std::string selected_spelling(const std::string& name);

// Hand a buffer or a file explicitly selected for reading to the engine's
// filename-based readers, without changing the data directory. Each open
// gets its own file position. The alias is local to the calling thread.
class FileAlias {
public:
    FileAlias(const void* bytes, std::size_t size);
    explicit FileAlias(const char* absolute);
    FileAlias(const FileAlias&) = delete;
    FileAlias& operator=(const FileAlias&) = delete;
    ~FileAlias();
    const char* name() const { return label; }

private:
    friend int open_file(const char*, int, bool);
    int fd = -1;
    char label[256]{};
    FileAlias* previous = nullptr;
    static thread_local FileAlias* current;
};

struct Path {
    Path() = default;
    Path(const Path &) = delete;
    Path &operator=(const Path &) = delete;
    ~Path();
    bool resolve(const char *input, bool create, bool directory = false);
    // Mixed patterns such as *.* may need .sav entries from a second folder.
    bool resolve_search(const char *pattern, Path &extra_saves);
    // Explicit save inspection never follows the engine's .sav redirection.
    bool resolve_inspection(const char *input);
    // For an absolute filename explicitly selected for read-only inspection.
    // Ordinary engine files must continue to use resolve().
    bool resolve_external_readonly(const char *input);
    int parent = -1;
    std::string leaf;

private:
    friend std::string selected_spelling(const std::string&);
    friend bool set_user_directory(const char*, bool);
    enum class Use { file, directory, inspection };
    bool resolve_game(const char *input, bool create, Use use, Path *extra_saves = nullptr);
    bool resolve_parts(std::string &path, bool create, bool directory, std::string* spelling = nullptr);
};

int open_file(const char *name, int rights, bool subfile = false);
bool remove_file(const char *name);
} // namespace ra2::files
