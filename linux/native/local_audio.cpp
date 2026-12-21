// SPDX-License-Identifier: GPL-3.0-or-later
#include "local_audio.h"
#include "game_archive.h"
#include "game_directory.h"
#include "trial_music.h"
#include "linux_wave.h"
#include "audio_archives.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <strings.h>
#include "../audio/theme_tracks.h"
#include "globals.h"
#include "house.h"
#include "houstype.h"
#include "scenario.h"
#include "session.h"
#include "side.h"

namespace ra2::trial {
namespace {
struct SongTitles {
    bool loaded = false;
    SongTitles()
    {
        for (auto* file : {"RA2MD.CSF", "RA2.CSF"}) {
            if (!CCFileClass(file).Is_Available(0)) continue;
            try {
                game::validate_csf(game::read_resource(file, 32 * 1024 * 1024));
                loaded = StringTable::LoadFile(file) != 0;
            } catch (const std::exception& e) {
                std::fprintf(stderr, "ra2: ignoring local song titles: %s\n", e.what());
            }
            break;
        }
    }
    ~SongTitles() { if (loaded) StringTable::Unload(); }
};
} // namespace

struct LocalAudio::Item {
    std::string id, title, side;
    int seconds, scenario;
    std::unique_ptr<CCFileClass> wave;
};

struct LocalAudio::Voice {
    std::string event;
    int side;
    std::unique_ptr<CCFileClass> wave;
};

LocalAudio::LocalAudio() = default;
LocalAudio::~LocalAudio()
{
    if (current == this) {
        audio::voice_file = nullptr;
        current = nullptr;
    }
}

void LocalAudio::read_voices(CCINIClass& expected)
{
    CCINIClass ini;
    if (!audio::load_catalog(ini, "EVAMD.INI", "EVA.INI")) return;
    // Only open samples for the names used by this particular trial.
    // Never change the shared list of engine event IDs or queue priorities.
    constexpr const char* factions[] = {"Allied", "Russian", "Yuri"};
    for (int i = 0; i < ini.Entry_Count("DialogList"); ++i) {
        const auto* key = ini.Get_Entry("DialogList", i);
        char event[64]{};
        if (!key || !ini.Get_String("DialogList", key, "", event, sizeof(event)) ||
            !expected.Is_Present(event) ||
            std::any_of(voices.begin(), voices.end(), [&](const Voice& v) { return !strcasecmp(v.event.c_str(), event); }))
            continue;
        for (int side = 0; side < 3; ++side) {
            char base[32]{};
            int count = ini.Get_String(event, factions[side], "", base, sizeof(base));
            if (count <= 0 || count > 8 || std::strpbrk(base, "/\\:")) continue;
            std::string name = std::string(base) + ".WAV";
            auto file = std::make_unique<CCFileClass>(name.c_str());
            int seconds = 0;
            if (file->Is_Available(0) && file->Open(FileClass::READ) && !file->Is_Resident() &&
                audio::validate_wave(*file, seconds))
                voices.push_back({event, side, std::move(file)});
        }
    }
}

void LocalAudio::read(CCINIClass& expected, CCINIClass& cues)
{
    game::Packages source;
    source.mount_core();
    const char* sound_archive = nullptr;
    {
        game::Packages sound;
        for (auto* name : audio::sound_archives) {
            if (!sound.optional(name)) continue;
            sound_archive = name;
            break;
        }
        read_voices(expected);
        read_effects(cues);
    }
    // The first mounted copy wins. Keep music in the sound pack available
    // only after the theme packs, matching the menu's lookup order.
    source.mount_themes();
    if (sound_archive) source.optional(sound_archive);
    CCINIClass ini;
    if (!audio::load_themes(ini)) return;
    SongTitles titles;
    const int rows = ini.Entry_Count("Themes");
    // Keep only the file handles, not the whole soundtrack in memory.
    for (int i = 0; i < rows && files.size() < 128; ++i) {
        char id[33]{}, side[64]{};
        const auto* key = ini.Get_Entry("Themes", i);
        if (!key || !ini.Get_String("Themes", key, "", id, sizeof(id)) ||
            std::strlen(id) >= 32 || !ini.Get_Bool(id, "Normal", true) ||
            std::any_of(files.begin(), files.end(), [&](const Item& t) { return !strcasecmp(id, t.id.c_str()); }))
            continue;
        const auto name = audio::theme_file(ini, id);
        if (name.empty() || name.size() >= _MAX_FNAME || name.find_first_of("/\\:") != name.npos) continue;
        auto file = std::make_unique<CCFileClass>(name.c_str());
        int seconds = 0;
        // Only retain actual open files. A buffer owned by an archive
        // would go out of scope before the first frame of the game.
        if (!file->Is_Available(0) || !file->Open(FileClass::READ) || file->Is_Resident() ||
            !audio::validate_wave(*file, seconds)) continue;
        auto title = titles.loaded ? audio::theme_title(ini, id) : std::string();
        ini.Get_String(id, "Side", "", side, sizeof(side));
        files.push_back({id, title.empty() ? id : title, side, seconds, ini.Get_Int(id, "Scenario", 0),
                         std::move(file)});
    }
}

bool LocalAudio::load(const char* directory)
{
    if (!directory || !*directory) return true;
    // This INI lives in the scratch directory, not the player's library.
    CCINIClass expected, cues;
    audio::load_catalog(cues, "SOUNDMD.INI", "SOUND.INI");
    audio::load_catalog(expected, "EVAMD.INI", "EVA.INI");
    const auto previous = std::filesystem::current_path();
    if (!platform::set_game_directory(directory)) return true;
    try {
        read(expected, cues);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ra2: cannot read local audio: %s\n", e.what());
        files.clear();
    }
    if (!platform::set_game_directory(previous.c_str())) return false;
    if (!files.empty() || !voices.empty()) current = this;
    if (!voices.empty()) {
        audio::voice_file = [](const char* name, int side) -> FileClass* {
            if (!current || !name) return nullptr;
            for (const auto& voice : current->voices)
                if (voice.side == side && !strcasecmp(voice.event.c_str(), name)) return voice.wave.get();
            return nullptr;
        };
        std::printf("ra2: %zu local voice samples\n", voices.size());
    }
    return true;
}

void Music::select_tracks(int number)
{
    if (!LocalAudio::current) return;
    for (const auto& item : LocalAudio::current->files) {
        if (!item.side.empty() && PlayerPtr) {
            const auto side = SideClass::From_Name(item.side.c_str());
            if (side != SIDE_NONE && side != PlayerPtr->Class->Side) continue;
        }
        if (Session.Type == GAME_NORMAL && Scen && (number ? number : Scen->Scenario) < item.scenario) continue;
        songs.push_back({item.title, item.seconds, item.wave.get()});
    }
}
} // namespace ra2::trial
