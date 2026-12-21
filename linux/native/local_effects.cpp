// SPDX-License-Identifier: GPL-3.0-or-later
#include "local_audio.h"
#include "game_archive.h"
#include "../audio/effect_samples.h"
#include "../files/file_path.h"
#include "audbag.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <strings.h>

extern AudioIDXData* AudioIDX;

namespace ra2::trial {
namespace {
struct Effect {
    AudioIDXEntry entry{};
    game::Bytes bytes;
};

struct CloseBank {
    void operator()(AudioIDXData* bank) const { bank->Destroy(); }
};
using Bank = std::unique_ptr<AudioIDXData, CloseBank>;

bool sample(Effect& out, AudioIDXData* bank, const char* name)
{
    if (!audio::effect_name(name)) return false;
    const auto filename = std::string(name) + ".WAV";
    CCFileClass file(filename.c_str());
    AudioFormat format{};
    if (file.Is_Available(0)) {
        if (audio::open_effect(file, out.entry)) {
            out.bytes.resize(out.entry.Size);
            if (file.Read(out.bytes.data(), out.entry.Size) == out.entry.Size) return true;
        }
        std::fprintf(stderr, "ra2: cannot read effect %s, trying sound bank\n", filename.c_str());
    }
    if (!bank || !bank->BagFile || !bank->BagFile->Is_Open()) return false;
    const int id = bank->FindSampleIndex(name);
    if (id < 0) return false;
    const auto& entry = bank->Samples[id];
    const int size = bank->BagFile->Size();
    bank->GetSampleInformation(id, &format);
    if (entry.Offset < 0 || entry.Offset > size || entry.Size > size - entry.Offset ||
        entry.Size > audio::effect_limit || !audio::detail::supported(format, entry.Size) ||
        !bank->OpenSample(id)) return false;
    out.bytes.resize(entry.Size);
    if (bank->ReadSample(out.bytes.data(), entry.Size) != entry.Size) return false;
    out.entry = entry;
    return true;
}

const char* alias(const char* event)
{
    constexpr struct { const char* cue; const char* key; } names[] = {
        {"Click", "GenericClick"}, {"Signal", "GenericBeep"}, {"Deny", "ScoldSound"},
        {"Construct", "Construction"}, {"Break", "BuildingDieSound"}, {"Ready", "CreateUnitSound"}
    };
    for (const auto& item : names)
        if (!strcasecmp(item.cue, event)) return item.key;
    return nullptr;
}

void install(const std::vector<Effect>& sounds)
try {
    // AudioCache already refers to the generated index. Keep its address,
    // sample IDs and names identical for saves, replays and LAN peers.
    if (!AudioIDX || !AudioIDX->BagFile || AudioIDX->CurrentSampleFile) return;
    auto bytes = game::read_resource("AUDIO.BAG", 1024 * 1024);
    std::vector<AudioIDXEntry> entries(AudioIDX->Samples, AudioIDX->Samples + AudioIDX->SampleCount);
    unsigned changed = 0;
    for (const auto& effect : sounds) {
        const int id = AudioIDX->FindSampleIndex(effect.entry.Name);
        if (id < 0) continue;
        auto& replacement = entries[id];
        replacement = effect.entry;
        replacement.Offset = int(bytes.size());
        bytes.insert(bytes.end(), effect.bytes.begin(), effect.bytes.end());
        ++changed;
    }
    if (!changed) return;
    files::FileAlias memory(bytes.data(), bytes.size());
    auto bag = std::make_unique<CCFileClass>(memory.name());
    // Open creates an independent file descriptor retained until audio shutdown.
    if (!bag->Open(FileClass::READ) || bag->Size() != int(bytes.size())) return;
    delete AudioIDX->BagFile;
    AudioIDX->BagFile = bag.release();
    std::copy(entries.begin(), entries.end(), AudioIDX->Samples);
    std::printf("ra2: %u local sound effects\n", changed);
} catch (const std::exception& error) {
    std::fprintf(stderr, "ra2: using generated sound effects: %s\n", error.what());
}
} // namespace

void LocalAudio::read_effects(CCINIClass& expected)
{
    CCINIClass catalog, rules;
    if (!audio::load_catalog(catalog, "SOUNDMD.INI", "SOUND.INI")) return;
    audio::load_catalog(rules, "RULESMD.INI", "RULES.INI");
    Bank bank(AudioIDXData::Create("audio", nullptr));
    std::vector<Effect> replacements;
    for (int i = 0; i < expected.Entry_Count("SoundList"); ++i) {
        char cue[32]{}, event[128]{};
        if (!expected.Get_String("SoundList", expected.Get_Entry("SoundList", i), "", cue, sizeof(cue)) ||
            std::strlen(cue) >= sizeof(AudioIDXEntry::Name)) continue;
        if (const char* key = alias(cue)) rules.Get_String("AudioVisual", key, "", event, sizeof(event));
        const char* wanted = *event ? event : cue;
        bool listed = false;
        for (int row = 0; row < catalog.Entry_Count("SoundList"); ++row) {
            char found[128]{};
            if (catalog.Get_String("SoundList", catalog.Get_Entry("SoundList", row), "", found, sizeof(found)) &&
                !strcasecmp(found, wanted)) { listed = true; break; }
        }
        char sounds[2048]{};
        if (!listed || !catalog.Get_String(wanted, "Sounds", "", sounds, sizeof(sounds))) continue;
        std::istringstream names(sounds);
        Effect effect;
        for (std::string name; names >> name;) {
            const auto* first = name.c_str() + std::strspn(name.c_str(), "$#");
            if (!sample(effect, bank.get(), first)) continue;
            std::memset(effect.entry.Name, 0, sizeof(effect.entry.Name));
            std::strcpy(effect.entry.Name, cue);
            replacements.push_back(std::move(effect));
            break;
        }
    }
    if (!replacements.empty())
        bind_effects = [sounds = std::move(replacements)] { install(sounds); };
}
} // namespace ra2::trial
