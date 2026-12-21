// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <functional>
#include <string>
#include <vector>

class CCINIClass;

namespace ra2::trial {
// Read-only handles belong to the launch, not to any one scenario or
// recording. A packed file keeps its original offset and length.
class LocalAudio {
public:
    LocalAudio();
    ~LocalAudio();
    LocalAudio(const LocalAudio&) = delete;
    LocalAudio& operator=(const LocalAudio&) = delete;
    bool load(const char* directory);
    std::function<void()> bind_effects;

private:
    friend class Music;
    struct Item;
    struct Voice;
    static inline LocalAudio* current;
    std::vector<Item> files;
    std::vector<Voice> voices;
    void read(CCINIClass& expected, CCINIClass& cues);
    void read_effects(CCINIClass& cues);
    void read_voices(CCINIClass& expected);
};
} // namespace ra2::trial
