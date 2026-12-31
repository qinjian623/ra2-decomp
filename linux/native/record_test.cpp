// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the engine's RECORD.BIN stream independently of savegames.
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "ccfile.h"
#include "ccini.h"
#include "input_events.h"
#include "house.h"
#include "houstype.h"
#include "goptions.h"
#include "mainloop.h"
#include "scenario.h"
#include "session.h"
#include "tactical.h"
#include "unit.h"
#include "window.h"
#include "event.h"
#include "queue.h"
#include "crc.h"

extern bool SpeedControlEnabled; // -SPEEDCONTROL
bool Save_Recording_Values(CCFileClass &);
bool Load_Recording_Values(CCFileClass &);

namespace {
constexpr int frames = 300;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "record_test:%d frame %d: %s\n", __LINE__, Frame, #expr); return 1; } } while (false)

struct Mission {
    Mission()
    {
        Debug_Map = false;
        Session.Type = GAME_NORMAL;
        SpeedControlEnabled = true;
        GameActive = true;
    }
    ~Mission()
    {
        Session.RecordFile.Close();
        Session.Record = Session.Play = false;
        TacticalActive = ScenarioActive = GameActive = false;
        Clear_Scenario();
    }
};

bool click(const Coord &coord, Uint8 button = SDL_BUTTON_LEFT)
{
    Point2D pixel;
    if (!TacticalMap->Coord_To_Pixel(coord, pixel)) return false;
    return ra2::events::push_click(SDL_Point{pixel.X + TacticalRect.X, pixel.Y + TacticalRect.Y}, button);
}

void trace(int first)
{
    const auto view = TacticalMap->Get_Tactical_Position();
    std::printf("frame %d view %d %d flags %d %d select %d", Frame, int(view.X), int(view.Y),
                int(Scen->LocalFlags[10].Value), int(Scen->GlobalFlags[12].Value), CurrentObject.Count());
    for (int i = 0; i < CurrentObject.Count(); ++i)
        std::printf(" %d", TargetClass(CurrentObject[i]).Encode());
    for (int i = 0; i < Units.Count(); ++i) {
        const auto &unit = *Units[i];
        const auto &p = unit.PositionCoord;
        std::printf(" unit %d %d %d %d %d %d %d", unit.House->HeapID, int(p.X), int(p.Y), int(p.Z),
                    unit.Strength, int(unit.Get_Mission()), int(unit.IsSelected));
    }
    // Clean_DoList pops executed commands without erasing the entries.
    for (int i = first; i != DoList.Get_Tail(); i = (i + 1) & (MAX_EVENTS * 128 - 1)) {
        auto &event = DoList.Get_Array()[i];
        std::printf(" event %d %d %d %d", int(event.Type), event.Frame, int(event.ID), int(event.IsExecuted));
        if (event.Type == EventClass::MEGAMISSION) {
            auto &order = event.Data.MegaMission;
            std::printf(" order %d %d %d %d", int(order.Mission), order.Whom.Encode(),
                        order.Target.Encode(), order.Destination.Encode());
        }
    }
    auto random = Scen->RandomNumber;
    std::printf(" random %d\n", random());
}

int run(const char *mode)
{
    Mission session;
    const bool playback = !std::strcmp(mode, "--play-mission");
    const bool record = !std::strcmp(mode, "--record-mission");
    Session.Play = playback;
    Session.Record = record;
    char name[] = "MISSION.MAP";
    auto &file = Session.RecordFile;
    if (playback) {
        CHECK(file.Open(FileClass::READ));
        if (!Load_Recording_Values(file)) {
            std::puts("Invalid recording header");
            return 2;
        }
        CHECK(!std::strcmp(Scen->ScenarioName, name));
        CHECK(Seed == 12345 && Options.GameSpeed == 0);
    } else {
        Seed = 12345;
        Options.GameSpeed = 0;
    }
    Scen->RandomNumber = Seed;
    NonCriticalRandomNumber = Seed;
    CHECK(Read_Scenario(name));
    CHECK(Frame == 0 && Units.Count() == 2 && PlayerPtr == Houses[0]);
    if (record) {
        CHECK(file.Open(FileClass::WRITE));
        CHECK(Save_Recording_Values(file));
        std::printf("layout %d %u\n", file.Seek(0, SEEK_CUR), unsigned(sizeof(EventClass)));
    }
    TacticalActive = ScenarioActive = true;
    const auto shown = ra2::window::presentations();
    for (int cycle = 0; cycle < frames; ++cycle) {
        CHECK(Frame == cycle);
        if (!playback) {
            if (Frame == 4 || Frame == 150) CHECK(click(Units[0]->PositionCoord));
            if (Frame == 10) CHECK(click(Cell(16, 18).As_Coord()));
            if (Frame == 48) TacticalMap->Scroll_Map(FACING_E, 40);
            if (Frame == 106) TacticalMap->Scroll_Map(FACING_W, 40);
            if (Frame == 145) CHECK(click(Units[0]->PositionCoord, SDL_BUTTON_RIGHT));
            if (Frame == 160) CHECK(click(Units[1]->PositionCoord));
        }
        int first = DoList.Get_Tail();
        const bool stopped = Main_Loop();
        if (stopped && playback && !GameActive) {
            std::printf("Playback stopped before completing frame %d\n", cycle);
            return 2;
        }
        CHECK(!stopped);
        CHECK(Frame == cycle + 1);
        trace(first);
    }
    CHECK(ra2::window::presentations() >= shown + frames);
    CHECK(Units.Count() == 1 && Units[0]->Strength > 0 && Units[0]->Strength < 120);
    if (playback) {
        CHECK(file.Seek(0, SEEK_CUR) == file.Size());
        CHECK(Main_Loop() && !GameActive && Frame == frames);
    }
    std::printf("Finished %d frames\n", Frame);
    return 0;
}
} // namespace

int run_record_test(const char *mode)
{
    // A full staging word in the diagnostic checksum must not be padded.
    CRCEngine bytes, block;
    const char sample[] = "TEST";
    for (int i = 0; i < 4; ++i) bytes(sample[i]);
    CHECK(bytes() == block(sample, 4));
    int status = run(mode);
    CHECK(!Units.Count() && !Houses.Count());
    return status;
}
