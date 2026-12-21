// SPDX-License-Identifier: GPL-3.0-or-later
#include "library.h"
#include "effect_samples.h"
#include <climits>
#include <map>
#include <set>
#include <sstream>
#include "../native/game_archive.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <strings.h>
#include "always.h"
#include "audbag.h"
#include "audio_archives.h"
#include "auddev.h"
#include "audevent.h"
#include "audplay.h"
#include "ccfile.h"
#include "ccini.h"
#include "globals.h"
#include "goptions.h"
#include "theme_tracks.h"
#include "theme.h"
#include "voc.h"
#include "vox.h"

extern int __fastcall FUN_00406B10(int enable);
extern void Audio_Shutdown();
extern int __fastcall AudioEventSetUp(AudioDevice*, AudioIDXData*);
extern void AudioEventCloseDown();
extern void AudioServiceAllEvents();
extern void FUN_007510D0(INIClass&);
extern void __fastcall FUN_00753000(INIClass&);
extern void Speech_Free_All();
extern void __fastcall Speech_Stop(bool clear);
extern void Set_EVA_Index(int index);
extern AudioDevice* AudioMainDevice;
extern AudioIDXData* AudioIDX;
extern MixFileClass* AudioMix;
extern MixFileClass* ScoresMix;
extern AudioAttribs* AudioScoreAttribs;
extern AudioAttribs* AudioFadeAttribs;
extern AudioStreamer* DAT_00B1D4CC;
extern int DAT_00B1D4C8;
extern int AudioEnabled;
extern DynamicVectorClass<VoxClass*> VoxArray;

namespace ra2::audio {
namespace {
Library* active = nullptr;
constexpr std::size_t none = std::size_t(-1);

bool exists(const char* name)
{
    return CCFileClass(name).Is_Available(0);
}

bool wave(const std::string& name)
{
    CCFileClass file(name.c_str());
    int seconds;
    return file.Is_Available(0) && file.Open(FileClass::READ) && validate_wave(file, seconds);
}

// OpenSample seeks to one entry's exact offset and then reads at most its
// Size. Append WAV payloads to the address space of the existing bank. Only
// the requested sample is opened, so browsing does not copy a whole BAG or
// keep every WAV open. The engine retains its normal event and loop handling.
class PreviewBank final : public CCFileClass {
    std::unique_ptr<CCFileClass> packed;
    std::map<int, AudioIDXEntry> loose;
    int length;
    CCFileClass wave;
    CCFileClass* current = nullptr;
public:
    explicit PreviewBank(int bytes) : length(bytes) {}

    bool append(AudioIDXEntry& entry)
    {
        if (entry.Size > INT_MAX - length) return false;
        entry.Offset = length;
        loose.emplace(length, entry);
        length += entry.Size;
        return true;
    }

    void adopt(CCFileClass* bag) { packed.reset(bag); }
    bool Is_Open() const override { return true; }
    int Size() override { return length; }

    int Seek(int pos, int dir) override
    {
        current = nullptr;
        wave.Close();
        if (dir != SEEK_SET || pos < 0 || pos >= length) return -1;
        auto found = loose.find(pos);
        if (found == loose.end()) {
            if (!packed || packed->Seek(pos, SEEK_SET) != pos) return -1;
            current = packed.get();
        } else {
            const auto& expected = found->second;
            char filename[sizeof(expected.Name) + 5]{};
            std::snprintf(filename, sizeof(filename), "%.*s.WAV", int(sizeof(expected.Name)), expected.Name);
            AudioIDXEntry info{};
            if (!wave.Set_Name(filename) || !open_effect(wave, info) || info.Size != expected.Size ||
                info.SampleRate != expected.SampleRate || info.Flags != expected.Flags ||
                info.ChunkSize != expected.ChunkSize) return -1;
            current = &wave;
        }
        return pos;
    }

    int Read(void* buffer, int size) override { return current ? current->Read(buffer, size) : 0; }
};

void add_local_effects(CCINIClass& ini)
{
    if (!AudioMainDevice || AudioDeviceChannels(AudioMainDevice) < 16 ||
        (AudioIDX && (!AudioEnabled || !AudioIDX->BagFile || AudioIDX->CurrentSampleFile))) return;

    const int size = AudioIDX ? AudioIDX->BagFile->Size() : 0;
    if (size < 0) return;
    auto bank = std::make_unique<PreviewBank>(size);
    const auto order = [](const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; };
    std::map<std::string, AudioIDXEntry, decltype(order)> entries(order);
    if (AudioIDX) {
        for (int i = 0; i < AudioIDX->SampleCount; ++i) {
            const auto& entry = AudioIDX->Samples[i];
            // The appended data must never repair out-of-range BAG offsets.
            if (entry.Offset >= 0 && entry.Offset <= size && entry.Size > 0 && entry.Size <= size - entry.Offset)
                entries.emplace(std::string(entry.Name, strnlen(entry.Name, sizeof(entry.Name))), entry);
        }
    }
    std::set<std::string, decltype(order)> checked(order);
    for (int i = 0; i < ini.Entry_Count("SoundList"); ++i) {
        char event[128]{}, samples[2048]{};
        if (!ini.Get_String("SoundList", ini.Get_Entry("SoundList", i), "", event, sizeof(event)) ||
            !ini.Get_String(event, "Sounds", "", samples, sizeof(samples))) continue;
        std::istringstream list(samples);
        for (std::string token; list >> token;) {
            const char* name = token.c_str() + std::strspn(token.c_str(), "$#");
            if (!effect_name(name) || !checked.emplace(name).second) continue;
            CCFileClass file((std::string(name) + ".WAV").c_str());
            AudioIDXEntry entry{};
            if (!file.Is_Available(0) || !open_effect(file, entry)) continue;
            std::memcpy(entry.Name, name, std::strlen(name));
            if (bank->append(entry)) entries[name] = entry;
        }
    }
    if (bank->Size() == size) return;

    // FindSampleIndex does a case-insensitive binary search. No events have
    // been registered yet, so no cached sample numbers need to be preserved.
    auto samples = std::make_unique<AudioIDXEntry[]>(entries.size());
    int count = 0;
    for (const auto& item : entries) samples[count++] = item.second;
    const bool standalone = !AudioIDX;
    if (standalone) AudioIDX = new AudioIDXData{};
    bank->adopt(AudioIDX->BagFile);
    AudioIDX->BagFile = bank.release();
    delete[] AudioIDX->Samples;
    AudioIDX->Samples = samples.release();
    AudioIDX->SampleCount = count;
    if (standalone) {
        // Startup created the output device without a sample cache.
        AudioEventCloseDown();
        AudioEnabled = AudioEventSetUp(AudioMainDevice, AudioIDX);
    }
}

// AudioEventSetUp gives AudioCacheCreate 1 MiB including one header per
// 8 KiB frame. eventLoadAndLockSamples keeps the attack, body and decay
// together for immediate events. Repeated references share one cache item.
bool fits_cache(const VocEvent& event)
{
    constexpr int page = 0x2000;
    constexpr int capacity = 0x100000 / (page + sizeof(AudioFrame));
    const int body_end = event.NumSamples - event.Decay;
    const bool delayed = event.MinDelay >= EVENT_MIN_DELAY;
    const bool all = event.Control & AUDIO_EVENT_CTRL_ALL;
    const bool random = event.Control & AUDIO_EVENT_CTRL_RANDOM;
    auto fits = [&](int intro, int begin, int end, int outro) {
        int free = capacity;
        int loaded[MAX_AUDIO_EVENT_SAMPLES];
        int count = 0;
        auto add = [&](int i) {
            const int id = event.SampleIndex[i];
            if (std::find(loaded, loaded + count, id) == loaded + count) {
                loaded[count++] = id;
                free -= 1 + (AudioIDX->Samples[id].Size - 1) / page;
            }
        };
        if (intro >= 0) add(intro);
        for (int i = begin; i < end; ++i) add(i);
        if (outro >= 0) add(outro);
        return free >= 0;
    };
    // Every possible random choice must fit. Delayed events schedule one
    // intro or body sample at a time and may hold a decay sample with it.
    const int last = (all || random) ? body_end : event.Attack + 1;
    for (int d = 0; d < std::max(1, event.Decay); ++d) {
        const int tail = event.Decay ? body_end + d : -1;
        if (delayed) {
            for (int i = 0; i < last; ++i)
                if (!fits(-1, i, i + 1, tail)) return false;
        } else {
            for (int a = 0; a < std::max(1, event.Attack); ++a) {
                const int head = event.Attack ? a : -1;
                if (all) {
                    if (!fits(head, event.Attack, body_end, tail)) return false;
                } else {
                    for (int i = event.Attack; i < last; ++i)
                        if (!fits(head, i, i + 1, tail)) return false;
                }
            }
        }
    }
    return true;
}

bool samples(const VocEvent& event, int size)
{
    if (!event.SamplesOK || event.NumSamples <= 0 || event.NumSamples > MAX_AUDIO_EVENT_SAMPLES ||
        event.Attack < 0 || event.Decay < 0 ||
        event.Attack >= event.NumSamples || event.Decay >= event.NumSamples - event.Attack) return false;
    for (int i = 0; i < event.NumSamples; ++i) {
        const int index = event.SampleIndex[i];
        if (index < 0 || index >= AudioIDX->SampleCount) return false;
        const auto& entry = AudioIDX->Samples[index];
        AudioFormat format{};
        AudioIDX->GetSampleInformation(index, &format);
        if (entry.Offset < 0 || entry.Offset > size || entry.Size > size - entry.Offset ||
            !detail::supported(format, entry.Size)) return false;
    }
    return fits_cache(event);
}

template<class Accept>
void filter(CCINIClass& ini, const char* section, Accept accept)
{
    for (int i = ini.Entry_Count(section)-1; i >= 0; --i) {
        const char* key = ini.Get_Entry(section, i);
        char name[256]{};
        if (!ini.Get_String(section, key, "", name, sizeof(name)) || !accept(name))
            ini.Clear(section, key);
    }
}

void set_volume(Kind kind, float value)
{
    value = std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
    switch (kind) {
    case Kind::music: Options.Set_Score_Volume(value, false); break;
    case Kind::voice: Options.Set_Voice_Volume(value, false); break;
    case Kind::sound: Options.Set_Sound_Volume(value, false); break;
    }
}
} // namespace

struct Library::Impl {
    std::unique_ptr<game::Packages> owned;
    bool initialized = false;
    const bool scores = ScoresPresent;
    int previous_side = -1;
    AudioController sound{};
    AudioStreamer* music = nullptr;
    struct Source {
        int index;
        std::string file;
    };
    std::vector<Item> items;
    std::vector<Source> sources;
    std::array<std::size_t, 3> last{none, none, none};

    void restore_side()
    {
        if (previous_side < 0) return;
        Set_EVA_Index(previous_side);
        previous_side = -1;
    }

    void themes()
    {
        CCINIClass ini;
        if (!load_themes(ini)) return;
        filter(ini, "Themes", [&](const char* name) {
            const auto file = theme_file(ini, name);
            return std::strlen(name) < 32 && !file.empty() && wave(file);
        });
        if (!ini.Entry_Count("Themes")) return;
        ScoresPresent = true;
        Theme.Init_Themes(ini);
        Theme.Scan();
        // Local WAVs use the same original streamer and score mix levels as
        // ThemeClass, independently of removable-media track selection.
        music = AudioStreamerCreate(AudioMainDevice, SECONDS(20));
        if (!music) return;
        AudioStreamerSetName(music, "Local music");
        AudioStreamerSetAttribs(music, AudioScoreAttribs);
        AudioStreamerSetFadeAttribs(music, AudioFadeAttribs);
        for (int i = 0; i < Theme.Max_Themes(); ++i) {
            const char* name = Theme.GetID(ThemeType(i));
            items.push_back({Kind::music, name, -1, theme_title(ini, name), Theme.Track_Length(ThemeType(i))});
            sources.push_back({i, theme_file(ini, name)});
        }
    }

    void voices()
    {
        CCINIClass ini;
        if (!DAT_00B1D4CC || !load_catalog(ini, "EVAMD.INI", "EVA.INI")) return;
        filter(ini, "DialogList", [](const char* name) { return std::strlen(name) < sizeof(VoxClass::Name); });
        FUN_00753000(ini);
        for (int i = 0; i < VoxArray.Count(); ++i) {
            const auto& voice = *VoxArray[i];
            for (int faction = 0; faction < 3; ++faction) {
                const char* base = voice.Files[2-faction];
                if (!*base || !wave(std::string(base) + ".WAV")) continue;
                items.push_back({Kind::voice, voice.Name, faction});
                sources.push_back({i, {}});
            }
        }
    }

    void sounds()
    {
        CCINIClass ini;
        if (!load_catalog(ini, "SOUNDMD.INI", "SOUND.INI")) return;
        add_local_effects(ini);
        if (!AudioEnabled || !AudioIDX || !AudioIDX->BagFile) return;
        FUN_007510D0(ini);
        const int size = AudioIDX->BagFile->Size();
        for (int i = 0; i < VocArray.Count(); ++i) {
            auto* event = VocArray[i]->Voc;
            if (event && samples(*event, size)) {
                items.push_back({Kind::sound, VocArray[i]->Name(), -1});
                sources.push_back({i, {}});
            }
        }
    }

    void init(game::Packages* packages, bool enable)
    {
        if (enable) {
            if (!packages) {
                owned = std::make_unique<game::Packages>();
                owned->mount_core();
                packages = owned.get();
            }
            packages->mount_themes();
            enable = std::any_of(std::begin(sound_archives), std::end(sound_archives), exists) ||
                     exists("AUDIO.IDX") || exists("SOUNDMD.INI") || exists("SOUND.INI") ||
                     exists("THEMEMD.INI") || exists("THEME.INI") ||
                     exists("EVAMD.INI") || exists("EVA.INI");
        }
        // Even a silent menu uses the engine's audio attributes when loading
        // its settings. The return value alone says nothing about hardware.
        FUN_00406B10(enable);
        initialized = true;
        sound.Init();
        set_volume(Kind::music, Options.ScoreVolume);
        set_volume(Kind::voice, Options.VoiceVolume);
        set_volume(Kind::sound, Options.SoundVolume);
        if (!AudioMainDevice) return;
        themes();
        voices();
        sounds();
    }

    ~Impl()
    {
        if (!initialized) return;
        sound.Stop();
        if (music) {
            AudioStreamerStop(music);
            AudioStreamerDestroy(music);
        }
        Theme.Free_Themes();
        Speech_Free_All();
        Free_Vocs();
        Audio_Shutdown();
        AudioEnabled = 0;
        AudioIDXData::Instance = nullptr;
        ScoresPresent = scores;
        restore_side();
    }
};

Library::Library(bool enable) : Library(nullptr, enable) {}
Library::Library(game::Packages& packages, bool enable) : Library(&packages, enable) {}

Library::Library(game::Packages* packages, bool enable)
{
    // The original engine owns one audio system. A nested viewer must not
    // shut down the mixer that is still in use by its caller.
    if (active || AudioMainDevice || AudioIDX || AudioMix || ScoresMix ||
        Theme.Max_Themes() || VocArray.Count() || VoxArray.Count()) return;
    impl = std::make_unique<Impl>();
    impl->init(packages, enable);
    active = this;
}

Library::~Library()
{
    if (active == this) active = nullptr;
}

Library* Library::current() { return active; }

const std::vector<Item>& Library::items() const
{
    static const std::vector<Item> empty;
    return impl ? impl->items : empty;
}

bool Library::play(std::size_t index)
{
    if (!impl || index >= impl->items.size()) return false;
    const auto& item = impl->items[index];
    const auto& source = impl->sources[index];
    stop(item.kind);
    switch (item.kind) {
    case Kind::music:
        if (!AudioStreamerPlayWAV(impl->music, source.file.c_str(), 1)) return false;
        break;
    case Kind::voice:
        // Speech can stay queued before Speak_AI chooses the WAV. Keep the
        // requested faction until that queue has finished, then restore it.
        impl->previous_side = DAT_00B1D4C8;
        Set_EVA_Index(item.side);
        VoxClass::PlayIndex(source.index);
        if (!Is_Speaking()) {
            impl->restore_side();
            return false;
        }
        break;
    case Kind::sound:
        if (!VocClass::PlayGlobal(source.index, 1.f, AUDIO_PAN_CENTER, &impl->sound)) return false;
        break;
    }
    impl->last[unsigned(item.kind)] = index;
    return true;
}

bool Library::play(Kind kind, const char* name, int side)
{
    if (!name) return false;
    for (std::size_t i = 0; i < items().size(); ++i) {
        const auto& item = items()[i];
        if (item.kind == kind && (item.side == -1 || side == -1 || item.side == side) &&
            !strcasecmp(item.name.c_str(), name))
            return play(i);
    }
    return false;
}

bool Library::next(Kind kind, int direction)
{
    const auto count = items().size();
    if (!count || unsigned(kind) >= impl->last.size()) return false;
    auto index = impl->last[unsigned(kind)];
    if (index == none) index = direction < 0 ? 0 : count - 1;
    for (std::size_t i = 0; i < count; ++i) {
        index = (index + (direction < 0 ? count-1 : 1)) % count;
        if (items()[index].kind == kind) return play(index);
    }
    return false;
}

bool Library::playing(Kind kind) const
{
    if (!impl || !AudioMainDevice) return false;
    switch (kind) {
    case Kind::music: return impl->music && AudioStreamerIsPlaying(impl->music);
    case Kind::voice: return Is_Speaking();
    case Kind::sound: return impl->sound.GetEvent() != nullptr;
    }
    return false;
}

void Library::volume(Kind kind, float value)
{
    if (impl) set_volume(kind, value);
}

void Library::stop(Kind kind)
{
    if (!impl || !AudioMainDevice) return;
    switch (kind) {
    case Kind::music: if (impl->music) AudioStreamerStop(impl->music); break;
    case Kind::voice: Speech_Stop(true); impl->restore_side(); break;
    case Kind::sound: impl->sound.Stop(); break;
    }
}

void Library::stop()
{
    stop(Kind::music);
    stop(Kind::voice);
    stop(Kind::sound);
}

void Library::poll()
{
    if (impl && AudioMainDevice) {
        AudioServiceAllEvents();
        if (impl->previous_side < 0) Speak_AI();
        else if (!Is_Speaking()) impl->restore_side();
    }
}
} // namespace ra2::audio
