// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace ra2::game { class Packages; }

namespace ra2::audio {
enum class Kind { music, voice, sound };

struct Item {
    Kind kind;
    std::string name; // INI section, also usable by play(kind, name).
    int side;         // -1 generic, 0 Allied, 1 Russian, 2 Yuri.
    std::string title{}; // Music title from the active CSF translation, when present.
    int seconds = 0;
};

// Main thread only. A borrowed Packages must have mount_core() called and
// outlive this object. With no audio the mixer settings still work.
class Library {
public:
    explicit Library(bool enable = true);
    explicit Library(game::Packages& packages, bool enable = true);
    ~Library();
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    static Library* current();
    const std::vector<Item>& items() const;
    bool play(std::size_t index);
    bool play(Kind kind, const char* name, int side = -1);
    bool next(Kind kind, int direction = 1);
    bool playing(Kind kind) const;
    void volume(Kind kind, float value); // 0.0 to 1.0, updates game options.
    void stop(Kind kind);
    void stop();
    void poll();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    Library(game::Packages* packages, bool enable);
};
} // namespace ra2::audio
