// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdlib>
#include <cstring>
#include "always.h"
#include "ccini.h"
#include "infantry.h"
#include "ra2enums.h"

// infatype.cpp keeps its sequence keys in DoType order.
extern const char* SequenceName[DO_COUNT];

namespace ra2::objects {
// A display-only table. InfantryTypeClass::DoControls also controls firing,
// movement and save data, so local artwork must never change that table.
class InfantryFrames {
    struct Run {
        int start = 0, count = 0, stride = 0;
    };
    std::array<Run,DO_COUNT> runs{};

    static Run parse(const char* p, int frames)
    {
        // As in Read_Sequence_INI, an omitted stride means one shared strip.
        // A fourth field gives the facing after an action, not a frame offset.
        int fields[3]{};
        for (int i = 0; i < 3; ++i) {
            char* end = nullptr;
            const long n = std::strtol(p,&end,10);
            if (p == end || n < 0 || n > frames) return {};
            fields[i] = int(n);
            p = end + std::strspn(end," \t");
            if (i == 1 && !*p) break;
            if (i < 2 && *p++ != ',') return {};
        }
        if (*p && *p != ',') return {};
        auto [start,count,stride] = fields;
        // Reserve the entire last direction, before any shadow frames.
        if (!count || count > frames-start || stride > (frames-start-count)/7) return {};
        return {start,count,stride};
    }

public:
    // body_frames excludes the optional second half of the SHP used for shadows.
    bool read(const CCINIClass& art, const char* graphic, int body_frames)
    {
        runs = {};
        if (!graphic || !*graphic || body_frames < 1 || body_frames > 65535) return false;
        char section[33]{};
        const int len = art.Get_String(graphic,"Sequence","",section,sizeof(section));
        if (!len) {
            if (body_frames != 1 && body_frames != 8) return false;
            runs.fill({0,1,body_frames == 8 ? 1 : 0});
            return true;
        }
        if (len > 31) return false;
        bool found = false;
        for (int i = 0; i < DO_COUNT; ++i) {
            char row[96]{};
            const int n = art.Get_String(section,SequenceName[i],"",row,sizeof(row));
            if (n <= 0 || n >= int(sizeof(row))-1) continue;
            runs[i] = parse(row,body_frames);
            if (runs[i].count) found = true;
        }
        return found;
    }

    // Pass the same direction as InfantryClass::Shape_Number(), the native
    // stage, DoControls[action].Count, Fetch_Rate() and simulation Frame.
    // Return -1 to let the original graphic handle a missing or invalid action.
    int at(DoType action, int dir32, int stage, int source_count, int rate, int tick) const
    {
        if (action == DO_NOTHING) action = DO_STAND_READY;
        if (unsigned(action) >= DO_COUNT || unsigned(dir32) >= 32 || stage < 0) return -1;
        const auto& run = runs[action];
        if (!run.count) return -1;
        // The generated Steps table has a single frame per direction. For
        // repeating movement, Doing_AI resets that stage on every step.
        // Use the same simulation clock and rate, independent of rendering.
        if (source_count == 1 && run.count > 1 && rate > 0 && tick >= 0 &&
            (action == DO_WALK || action == DO_CRAWL || action == DO_SWIM ||
             action == DO_FLY || action == DO_PANIC || action == DO_CARRY))
            stage = tick / rate;
        return run.start + InfantryClass::HumanShape[dir32] * run.stride + stage % run.count;
    }
};
} // namespace ra2::objects
