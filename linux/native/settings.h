// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shortcuts.h"
#include <memory>
#include <string>

namespace ra2::game {
// Directory changes apply to the Linux menu and the games it launches.
// Other command-line actions always keep their own working directory.
void init_menu_directory(bool use_saved);
enum class FolderResult { saved, temporary, unavailable };
FolderResult change_menu_directory(const std::string& path); // Empty resets to the launch folder.

// Read the game's files first, then the Linux user's changes. The game
// directory is always read-only. Load menu options only after mixer setup.
Bindings load_settings(bool menu, bool use_profile = true);
bool save_settings(const Bindings& keys, const Bindings& previous = {});
void refresh_settings(Bindings& keys);
// Copy only the generated skirmish dialog's starting rules to/from ConfigINI.
void load_skirmish_settings();
bool save_skirmish_settings();
// A read-only menu profile can still supply confirmed edits to its children.
inline constexpr char menu_settings_env[] = "RA2_TRIAL_MENU_SETTINGS";
const std::string& pending_menu_settings();
// Apply per-player audio and controls without changing shared game timing.
void load_network_settings();
// The command-line movie player starts before the game mixer is available.
void load_movie_volume();
// Call before loading a GAME_NORMAL scenario, which assigns both sides'
// difficulty from Options during Read_Scenario.
void prepare_mission_difficulty(bool self_test);
int stop_key(const Bindings& keys);

// The generated missions own their command list, video surfaces and scratch
// INI files. Only user preferences cross the process boundary.
class TrialSettings {
    struct State;
    std::unique_ptr<State> state;
public:
    explicit TrialSettings(bool self_test);
    ~TrialSettings();
    void restore() const;
    void after_menu();
};
} // namespace ra2::game
