// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pixels.h"

namespace ra2::trial {
class Campaign {
    int chapter = 1, chapters = 2;
    bool custom = false;
public:
    // A production mission is already running when its controls are attached.
    bool attach(int count);
    bool load(const char* save, bool already_loaded = false);
    bool advance();
    bool next() const;
    void draw(pixels::Canvas panel, bool ready, bool paused, const char* outcome, const char* note) const;
    int number() const { return chapter; }
    int total() const { return chapters; }
};

struct CampaignExercise {
    int stage = 0;
    bool input(const Campaign&, bool paused, bool ended);
    bool complete() const { return stage == 14; }
};
} // namespace ra2::trial
