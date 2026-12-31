// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <vector>
#include <tuple>
#include "settings.h"
#include "art_profile.h"
#include "../files/file_path.h"
#include "game_directory.h"
#include "always.h"
#include "ccfile.h"
#include "ccini.h"
#include "command.h"
#include "_command.h"
#include "vector.h"
#include "globals.h"
#include "goptions.h"
#include "techno.h"
#include "xpipe.h"
#include "xstraw.h"

extern CCINIClass ConfigINI;

namespace ra2::game {
namespace {
constexpr char section[] = "Software\\ra2-decomp\\Menu";
constexpr char profile[] = "Settings";
constexpr char skirmish[] = "Skirmish";
constexpr char directory[] = "GameDirectory";
std::string launch_folder;
constexpr int capacity = 65536;
std::unique_ptr<CCINIClass> menu_defaults;
Bindings menu_keys;
std::string pending;
bool menu_write_failed = false;
void remember_menu(const Bindings& keys);

struct Key {
    HKEY handle = nullptr;
    ~Key() { if (handle) RegCloseKey(handle); }
};

bool read(CCINIClass& ini, const char* name = profile)
{
    Key key;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, section, 0, KEY_READ, &key.handle)) return false;
    DWORD size = capacity, type = 0;
    std::vector<BYTE> data(size);
    if (RegQueryValueExA(key.handle, name, nullptr, &type, data.data(), &size) ||
        type != REG_BINARY || !size) return false;
    BufferStraw input(data.data(), size);
    return ini.Load(input, false) && ini.Get_Int("Linux", "Version", 0) == 1;
}

// The active directory belongs to the generated mission. Use the same
// case-insensitive, read-only lookup as other external files in the engine.
bool installed(CCINIClass& ini, const char* name)
{
    const char* folder = std::getenv("RA2_TRIAL_GAME_DIR");
    if (!folder || *folder != '/') return false;
    try {
        files::FileAlias alias((std::filesystem::path(folder) / name).c_str());
        CCFileClass file(alias.name());
        return ini.Load(file, false) != 0;
    } catch (const std::system_error&) {
        return false;
    }
}

void trial_preferences(CCINIClass& game, CCINIClass& user)
{
    installed(game, "RA2MD.INI");
    if (!read(user)) user.Clear();
    const char* edits = std::getenv(menu_settings_env);
    if (edits && *edits && std::strlen(edits) < capacity) {
        // INIClass::Load merges new entries with the user's saved values.
        BufferStraw input(edits, int(std::strlen(edits)));
        user.Load(input, false);
    }
}

enum class Scope { menu, offline, network };

Bindings read_keys(CCINIClass& ini, Bindings defaults, Scope scope = Scope::menu, CCINIClass* keyboard = nullptr)
{
    Bindings keys;
    if (keyboard) {
        // Match Init_Hotkeys against the engine's current command list. A
        // replaced or cleared key must not evict another trial command.
        for (int i = 0; i < keyboard->Entry_Count("Hotkey"); ++i) {
            const char* name = keyboard->Get_Entry("Hotkey", i);
            const int k = keyboard->Get_Int("Hotkey", name, 0);
            if (k <= 0 || k > 0x7ff || TrialShortcuts::conflict(k) ||
                ini.Get_Int("Hotkey", name, -1) >= 0) continue;
            const bool reserved = std::any_of(defaults.begin(), defaults.end(), [name](const auto& entry) {
                return (entry.first == VK_ESCAPE || entry.first == VK_DELETE || entry.first == VK_SPACE) &&
                       entry.second == name;
            });
            if (reserved) continue;
            for (int c = 0; c < AllCommands.Count(); ++c) {
                if (!std::strcmp(AllCommands[c]->Get_Unique_Name(), name)) {
                    keys[k] = name;
                    break;
                }
            }
        }
    }
    // A missing entry inherits the installation's key. Zero means the
    // player cleared that shortcut, including after a conflicting bind.
    for (auto it = defaults.begin(); it != defaults.end();) {
        if (it->first != VK_ESCAPE && it->first != VK_DELETE && it->first != VK_SPACE &&
            ini.Get_Int("Hotkey", it->second.c_str(), -1) == 0) it = defaults.erase(it);
        else ++it;
    }
    for (int i = 0; i < ini.Entry_Count("Hotkey"); ++i) {
        const char* command = ini.Get_Entry("Hotkey", i);
        const int k = ini.Get_Int("Hotkey", command, 0);
        if (k <= 0 || k > 0x7ff) continue;
        // A menu binding can be unavailable in just this mode (e.g. D
        // deploys the base). Skip it before merging, so a free default
        // survives but a valid reassignment of that key still wins.
        if (scope != Scope::menu && TrialShortcuts::conflict(k)) continue;
        keys[k] = command;
    }
    return Shortcuts::merge(std::move(defaults), keys);
}

void store_keys(CCINIClass& ini, const Bindings& previous, const Bindings& keys, bool changes_only)
{
    for (const auto& [key, command] : previous) {
        auto at = keys.find(key);
        if (at == keys.end() || at->second != command) ini.Put_Int("Hotkey", command.c_str(), 0);
    }
    for (const auto& [key, command] : keys) {
        auto at = previous.find(key);
        if (!changes_only || at == previous.end() || at->second != command)
            ini.Put_Int("Hotkey", command.c_str(), key);
    }
}

bool mission_override()
{
    const auto* value = std::getenv("RA2_TRIAL_DIFFICULTY");
    if (!value || *value < '0' || *value > '2' || value[1]) return false;
    Options.Difficulty = *value - '0';
    return true;
}

float volume(CCINIClass& ini, const char* key, float current)
{
    const float value = ini.Get_Float("Audio", key, current);
    return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
}

void apply(CCINIClass& ini, Scope scope = Scope::menu)
{
    if (scope != Scope::network) {
        Options.GameSpeed = std::clamp(ini.Get_Int("Options", "GameSpeed", Options.GameSpeed), 0, 6);
        if (scope != Scope::offline || !mission_override())
            Options.Difficulty = std::clamp(ini.Get_Int("Options", "Difficulty", Options.Difficulty), 0, 2);
    }
    Options.ScrollRate = std::clamp(ini.Get_Int("Options", "ScrollRate", Options.ScrollRate), 0, 6);
    Options.ScrollMethod = ini.Get_Int("Options", "ScrollMethod", Options.ScrollMethod);
    Options.ScrollMethod = Options.Get_Scroll_Method();
    Options.AutoScroll = ini.Get_Bool("Options", "AutoScroll", Options.AutoScroll);
    Options.DetailLevel = std::clamp(ini.Get_Int("Options", "DetailLevel", Options.DetailLevel), 0, 2);
    Options.ActionLines = ini.Get_Bool("Options", "UnitActionLines", Options.ActionLines);
    Options.ShowHidden = ini.Get_Bool("Options", "ShowHidden", Options.ShowHidden);
    Options.ToolTips = ini.Get_Bool("Options", "ToolTips", Options.ToolTips);
    if (scope == Scope::menu) {
        Options.ScreenWidth = std::clamp(ini.Get_Int("Video", "ScreenWidth", Options.ScreenWidth), 640, 4096);
        Options.ScreenHeight = std::clamp(ini.Get_Int("Video", "ScreenHeight", Options.ScreenHeight), 480, 4096);
    }
    Options.InGameMusic = ini.Get_Bool("Audio", "InGameMusic", Options.InGameMusic);
    Options.Set_Repeat(ini.Get_Bool("Audio", "IsScoreRepeat", Options.IsScoreRepeat));
    Options.Set_Shuffle(!Options.IsScoreRepeat && ini.Get_Bool("Audio", "IsScoreShuffle", Options.IsScoreShuffle));
    Options.Set_Score_Volume(volume(ini, "ScoreVolume", Options.ScoreVolume), false);
    Options.Set_Sound_Volume(volume(ini, "SoundVolume", Options.SoundVolume), false);
    Options.Set_Voice_Volume(volume(ini, "VoiceVolume", Options.VoiceVolume), false);
}

void load_trial_settings(CCINIClass& game, CCINIClass& user, Scope scope)
{
    trial_preferences(game, user);
    if (game.Section_Count()) apply(game, scope);
    if (user.Section_Count()) apply(user, scope);
    CCINIClass keyboard;
    const bool have_keys = installed(keyboard, "KeyboardMD.INI");
    if (have_keys || user.Entry_Count("Hotkey"))
        Shortcuts::restore(read_keys(user, Shortcuts::capture(), scope, have_keys ? &keyboard : nullptr));
}
} // namespace

void init_menu_directory(bool use_saved)
{
    launch_folder = files::game_root();
    if (!use_saved) return;
    Key key;
    char path[4096]{};
    DWORD size = sizeof(path), type = 0;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, section, 0, KEY_READ, &key.handle) ||
        RegQueryValueExA(key.handle, directory, nullptr, &type, reinterpret_cast<BYTE*>(path), &size) ||
        type != REG_SZ || size < 2 || size > sizeof(path) || path[0] != '/' ||
        path[size-1] || std::strlen(path) != size-1) return;
    if (!platform::set_game_directory(path))
        std::fprintf(stderr, "ra2: saved game folder unavailable, using %s\n", launch_folder.c_str());
}

FolderResult change_menu_directory(const std::string& path)
{
    const auto& target = path.empty() ? launch_folder : path;
    if (target.empty() || target.front() != '/' || target.find('\0') != target.npos ||
        !platform::set_game_directory(target.c_str())) return FolderResult::unavailable;

    Key key;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, section, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_WRITE, nullptr, &key.handle, nullptr)) return FolderResult::temporary;
    if (path.empty()) {
        const auto rc = RegDeleteValueA(key.handle, directory);
        if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) return FolderResult::temporary;
    } else {
        auto name = files::game_root();
        if (name.size() >= 4096 || RegSetValueExA(key.handle, directory, 0, REG_SZ,
                reinterpret_cast<const BYTE*>(name.c_str()), DWORD(name.size() + 1)))
            return FolderResult::temporary;
    }
    return FolderResult::saved;
}

Bindings load_settings(bool menu, bool use_profile)
{
    const int previous_width = Options.ScreenWidth, previous_height = Options.ScreenHeight;
    if (menu) {
        // Rescanning or changing the installation must also forget entries
        // missing from the new INI, including the old network destination.
        static const GameOptionsClass initial = Options;
        Options = initial;
        Options.GameSpeed = 4; // Same default as a new offline game.
        if (Options.ScreenWidth < 0) Options.ScreenWidth = 800;
        if (Options.ScreenHeight < 0) Options.ScreenHeight = 600;
        ConfigINI.Clear();
        CCFileClass file("RA2MD.INI");
        if (file.Is_Available(0) && !ConfigINI.Load(file, false)) ConfigINI.Clear();
        Options.Load_Settings();
        apply(ConfigINI);
    }
    CCINIClass ini;
    Shortcuts scope({});
    if (use_profile && read(ini)) {
        if (menu) apply(ini);
        Shortcuts::restore(read_keys(ini, scope.capture()));
    }
    auto keys = scope.capture();
    if (menu) {
        // Keep only edits confirmed in this session if the profile could not
        // be written. All other values must come from the new installation.
        const bool keep_size = menu_write_failed && menu_defaults &&
            (menu_defaults->Get_Int("Video", "ScreenWidth", previous_width) != previous_width ||
             menu_defaults->Get_Int("Video", "ScreenHeight", previous_height) != previous_height);
        auto edits = std::move(pending);
        remember_menu(keys);
        if (keep_size) {
            Options.ScreenWidth = previous_width;
            Options.ScreenHeight = previous_height;
        }
        if (!edits.empty()) {
            CCINIClass changes;
            BufferStraw buffer(edits.data(), int(edits.size()));
            if (changes.Load(buffer, false)) {
                apply(changes);
                keys = read_keys(changes, std::move(keys));
                pending = std::move(edits);
            }
        }
        menu_write_failed = keep_size || !pending.empty();
    }
    return keys;
}

void load_movie_volume()
{
    // Options.Set_Voice_Volume updates the game mixer. Standalone BIK and
    // VQA playback read this field directly and open their own audio device.
    CCINIClass game, user;
    CCFileClass file("RA2MD.INI");
    if (file.Is_Available(0) && game.Load(file, false))
        Options.VoiceVolume = volume(game, "VoiceVolume", Options.VoiceVolume);
    if (read(user))
        Options.VoiceVolume = volume(user, "VoiceVolume", Options.VoiceVolume);
}

void load_network_settings()
{
    CCINIClass game, user;
    load_trial_settings(game, user, Scope::network);
    TechnoClass::Set_Action_Lines(Options.ActionLines);
}

void refresh_settings(Bindings& keys)
{
    // A stale profile can also undo a resolution change, which the menu
    // passes on the command line rather than in the preferences below.
    if (menu_write_failed) return;
    CCINIClass ini;
    if (!read(ini)) return;
    apply(ini);
    Shortcuts scope({});
    Shortcuts::restore(read_keys(ini, scope.capture()));
    keys = scope.capture();
    remember_menu(keys);
}

const std::string& pending_menu_settings() { return pending; }

namespace {
void store_options(CCINIClass& ini)
{
    ini.Put_Int("Linux", "Version", 1);
    ini.Put_Int("Options", "GameSpeed", Options.GameSpeed);
    ini.Put_Int("Options", "ScrollRate", Options.ScrollRate);
    ini.Put_Int("Options", "ScrollMethod", Options.Get_Scroll_Method());
    ini.Put_Bool("Options", "AutoScroll", Options.AutoScroll);
    ini.Put_Int("Options", "DetailLevel", Options.DetailLevel);
    ini.Put_Bool("Options", "UnitActionLines", Options.ActionLines);
    ini.Put_Bool("Options", "ShowHidden", Options.ShowHidden);
    ini.Put_Bool("Options", "ToolTips", Options.ToolTips);
    ini.Put_Bool("Audio", "InGameMusic", Options.InGameMusic);
    ini.Put_Bool("Audio", "IsScoreRepeat", Options.IsScoreRepeat);
    ini.Put_Bool("Audio", "IsScoreShuffle", !Options.IsScoreRepeat && Options.IsScoreShuffle);
    ini.Put_Float("Audio", "ScoreVolume", Options.ScoreVolume);
    ini.Put_Float("Audio", "SoundVolume", Options.SoundVolume);
    ini.Put_Float("Audio", "VoiceVolume", Options.VoiceVolume);
}

std::string serialize(CCINIClass& ini)
{
    std::string data(capacity, '\0');
    BufferPipe output(data.data(), data.size());
    const int size = ini.Save(output, false);
    if (size <= 0 || size >= capacity) return {};
    data.resize(size);
    return data;
}

bool write(CCINIClass& ini, const char* name = profile)
{
    const auto data = serialize(ini);
    if (data.empty()) return false;
    Key key;
    return !RegCreateKeyExA(HKEY_CURRENT_USER, section, 0, nullptr, REG_OPTION_NON_VOLATILE,
                            KEY_WRITE, nullptr, &key.handle, nullptr) &&
           !RegSetValueExA(key.handle, name, 0, REG_BINARY,
                           reinterpret_cast<const BYTE*>(data.data()), DWORD(data.size()));
}

// SessionOptionsClass also writes map and slot choices. Only transfer the
// three sliders and four enabled checkboxes from the generated dialog.
// A malformed value leaves that control at its own default.
void copy_skirmish_settings(const CCINIClass& source, CCINIClass& target)
{
    auto slider = [&](const char* key, int low, int high) {
        char text[16];
        const int size = source.Get_String(skirmish, key, "", text, sizeof(text));
        if (size < 1 || size > 5) return;
        int value = 0;
        const auto result = std::from_chars(text, text + size, value);
        if (result.ec == std::errc{} && result.ptr == text + size && value >= low && value <= high)
            target.Put_Int(skirmish, key, value);
    };
    slider("GameSpeed", 0, 6);
    slider("Credits", 2500, 20000);
    slider("UnitCount", 0, 10);
    for (const auto* key : {"ShortGame", "BuildOffAlly", "MCVRepacks", "CratesAppear", "SuperWeaponsAllowed"}) {
        char text[8];
        source.Get_String(skirmish, key, "", text, sizeof(text));
        if (!std::strcmp(text, "yes")) target.Put_Bool(skirmish, key, true);
        else if (!std::strcmp(text, "no")) target.Put_Bool(skirmish, key, false);
    }
}

void remember_menu(const Bindings& keys)
{
    menu_defaults = std::make_unique<CCINIClass>();
    store_options(*menu_defaults);
    menu_defaults->Put_Int("Options", "Difficulty", Options.Difficulty);
    menu_defaults->Put_Int("Video", "ScreenWidth", Options.ScreenWidth);
    menu_defaults->Put_Int("Video", "ScreenHeight", Options.ScreenHeight);
    menu_keys = keys;
    pending.clear();
    menu_write_failed = false;
}

void remember_edits(CCINIClass& current, const Bindings& keys)
{
    if (!menu_defaults) return;
    // Only send confirmed changes. In particular, the menu's default speed
    // and the command-line resolution must not leak into other game modes.
    CCINIClass edits;
    for (auto part : {"Options", "Audio"}) {
        for (int i = 0; i < menu_defaults->Entry_Count(part); ++i) {
            const auto name = menu_defaults->Get_Entry(part, i);
            char old[64], value[64];
            menu_defaults->Get_String(part, name, "", old, sizeof(old));
            current.Get_String(part, name, "", value, sizeof(value));
            if (std::strcmp(old, value)) edits.Put_String(part, name, value);
        }
    }
    store_keys(edits, menu_keys, keys, true);
    pending = edits.Section_Count() ? serialize(edits) : std::string{};
}

auto trial_options(const OptionsClass& o)
{
    return std::tie(o.GameSpeed, o.ScrollRate, o.ScrollMethod, o.AutoScroll, o.DetailLevel,
                    o.ActionLines, o.ShowHidden, o.ToolTips, o.InGameMusic, o.IsScoreRepeat,
                    o.IsScoreShuffle, o.ScoreVolume, o.SoundVolume, o.VoiceVolume);
}
} // namespace

namespace {
std::string art_key(const std::string& folder)
{
    // Registry names ignore case. Encode the bytes of the selected Linux
    // directory so that distinct folders such as Maps and maps stay separate.
    constexpr char digit[] = "0123456789abcdef";
    std::string key = "TrialArt-";
    for (unsigned char c : folder) {
        key += digit[c >> 4];
        key += digit[c & 15];
    }
    return key;
}
}

bool load_art_profile(CCINIClass& choices, const std::string& folder)
{
    return !folder.empty() && read(choices,art_key(folder).c_str());
}

bool has_art_profile()
{
    CCINIClass choices;
    return load_art_profile(choices,files::game_root());
}

void current_art_choices(CCINIClass& choices)
{
    const auto root = files::game_root();
    if (root.empty() || load_art_profile(choices,root)) return;
    // Keep other roles from the loose profile when the first selection
    // is made. A MIX, map or replay cannot supply a local preference.
    choices.Clear();
    const auto path = files::selected_spelling((std::filesystem::path(root) / "TRIALART.INI").string());
    if (!import_art_profile(choices,path)) choices.Clear();
}

ArtProfileResult save_art_choices(CCINIClass& choices)
{
    const auto root = files::game_root();
    if (root.empty() || !choices.Put_Int("Linux","Version",1)) return ArtProfileResult::unavailable;
    return write(choices,art_key(root).c_str()) ? ArtProfileResult::saved : ArtProfileResult::unavailable;
}

ArtProfileResult set_art_profile(const std::string& file)
{
    using Status = ArtProfileResult;
    const auto root = files::game_root();
    if (root.empty()) return Status::unavailable;
    const auto name = art_key(root);
    if (file.empty()) {
        Key key;
        auto rc = RegOpenKeyExA(HKEY_CURRENT_USER,section,0,KEY_SET_VALUE,&key.handle);
        if (!rc) rc = RegDeleteValueA(key.handle,name.c_str());
        return !rc || rc == ERROR_FILE_NOT_FOUND ? Status::saved : Status::unavailable;
    }
    CCINIClass choices;
    if (!import_art_profile(choices,file)) return Status::invalid;
    return save_art_choices(choices);
}

void load_skirmish_settings()
{
    CCINIClass ini;
    if (read(ini, skirmish)) copy_skirmish_settings(ini, ConfigINI);
}

bool save_skirmish_settings()
{
    // Keep skirmish speed independent of the main menu and other games.
    CCINIClass ini;
    ini.Put_Int("Linux", "Version", 1);
    copy_skirmish_settings(ConfigINI, ini);
    return ini.Entry_Count(skirmish) == 8 && write(ini, skirmish);
}

bool save_settings(const Bindings& keys, const Bindings& previous)
{
    CCINIClass ini;
    read(ini);
    store_options(ini);
    // Only the main menu can change the profile's difficulty. A loaded
    // mission or replay can have a different value for the current world.
    ini.Put_Int("Options", "Difficulty", Options.Difficulty);
    ini.Put_Int("Video", "ScreenWidth", Options.ScreenWidth);
    ini.Put_Int("Video", "ScreenHeight", Options.ScreenHeight);
    store_keys(ini, pending.empty() ? previous : menu_keys, keys, false);
    if (!write(ini)) {
        menu_write_failed = true;
        remember_edits(ini, keys);
        return false;
    }
    remember_menu(keys);
    return true;
}

void prepare_mission_difficulty(bool self_test)
{
    if (mission_override() || self_test) return;
    // Controls and sound are initialized later. Keep their defaults
    // intact until TrialSettings captures them.
    CCINIClass game, user;
    trial_preferences(game, user);
    const int difficulty = game.Get_Int("Options", "Difficulty", Options.Difficulty);
    Options.Difficulty = std::clamp(user.Get_Int("Options", "Difficulty", difficulty), 0, 2);
}

struct TrialSettings::State {
    CCINIClass game, ini;
    OptionsClass saved = Options;
    Bindings keys = Shortcuts::capture();
};

TrialSettings::TrialSettings(bool self_test)
{
    if (self_test) return;
    state = std::make_unique<State>();
    Options.GameSpeed = 4; // Default when no Linux profile exists yet.
    load_trial_settings(state->game, state->ini, Scope::offline);
    state->keys = Shortcuts::capture();
    state->saved = Options;
}

TrialSettings::~TrialSettings() = default;

void TrialSettings::restore() const
{
    // Frame timing in automated runs must not depend on the user's profile.
    Options.GameSpeed = state ? state->saved.GameSpeed : 0;
    if (!state) return;
    if (state->game.Section_Count()) apply(state->game, Scope::offline);
    apply(state->ini, Scope::offline);
    TechnoClass::Set_Action_Lines(Options.ActionLines);
    Shortcuts::restore(state->keys);
}

void TrialSettings::after_menu()
{
    if (!state) return;
    const auto keys = Shortcuts::capture();
    if (keys == state->keys && trial_options(Options) == trial_options(state->saved)) return;
    // Only propagate bindings that actually changed. The generated
    // KeyboardMD.ini may contain additional shortcuts used by the trial.
    store_keys(state->ini, state->keys, keys, true);
    state->saved = Options;
    state->keys = keys;
    store_options(state->ini);
    if (!write(state->ini))
        std::fprintf(stderr, "ra2: trial settings apply only to this session, profile is read-only or unavailable\n");
}

int stop_key(const Bindings& keys)
{
    for (const auto& [key, command] : keys)
        if (command == "StopObject") return key;
    return 0;
}
} // namespace ra2::game
