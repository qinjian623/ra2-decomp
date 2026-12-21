// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_record.h"
#include "always.h"
#include "globals.h"
#include "ccfile.h"
#include "session.h"
#include "house.h"
#include "event.h"
#include "queue.h"
#include "goptions.h"
#include "scenario.h"
#include <algorithm>
#include <iterator>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern bool (*TrialOrderFilter)(const EventClass&);
extern bool TrialPlaybackClock;

namespace ra2::trial {
// Only simulation orders belong in a local replay. The network queue also
// contains timing reports and connection management, which must never be
// acted on during offline viewing. Chat and beacons use separate packets.
bool match_order(const EventClass& order)
{
    using E = EventClass;
    switch (order.Type) {
    case E::POWERON: case E::POWEROFF: case E::ALLY: case E::GAMESPEED:
    case E::MEGAMISSION: case E::MEGAMISSION_F: case E::IDLE: case E::SCATTER:
    case E::DESTRUCT: case E::DEPLOY: case E::DETONATE: case E::PLACE:
    case E::PRODUCE: case E::SUSPEND: case E::ABANDON: case E::PRIMARY:
    case E::SPECIAL_PLACE: case E::EXIT: case E::ANIMATION: case E::REPAIR:
    case E::SELL: case E::SELLCELL: case E::ARCHIVE: case E::PLAN_CONNECT:
    case E::PLAN_COMMIT: case E::PLAN_NODE_DELETE: case E::ALL_CHEER: case E::ABANDON_ALL:
        return true;
    default:
        return false;
    }
}

namespace {
// RECORD.BIN contains a full EventClass even for a one-target command.
// Retain only that event's payload, clearing the unused union and bitfield
// bytes before the launcher copies the stream out of the temporary folder.
bool normalize(EventClass& event, int frame, bool writing)
{
    if (!PlayerPtr || event.Type >= EventClass::LAST_EVENT || event.Frame != frame) return false;
    if (event.Type == EventClass::GAMESPEED &&
        (event.Data.General.Value < 0 || event.Data.General.Value > 6)) return false;
    // A newly constructed factory queues its own rally point, including
    // shipyards built by the skirmish AI (BuildingClass::Assign_Rally_Point).
    if (Session.Type == GAME_IPX || Session.Type == GAME_NULL_MODEM) {
        const int seat = event.ID;
        if (!match_order(event) || seat < 0 || seat >= Session.MaxPlayers || seat >= Houses.Count() ||
            !Houses[seat]) return false;
        if (event.Type == EventClass::ALLY &&
            (event.Data.General.Value < 0 || event.Data.General.Value >= Session.MaxPlayers ||
             event.Data.General.Value == seat)) return false;
    } else if (event.ID != PlayerPtr->HeapID) {
        const int seat = event.ID;
        if (Session.Type != GAME_SKIRMISH || event.Type != EventClass::ARCHIVE ||
            seat < 0 || seat >= Session.MaxPlayers || seat >= Houses.Count() ||
            !Houses[seat] || Houses[seat]->IsHuman) return false;
    }
    EventClass clean;
    std::memset(&clean, 0, sizeof(clean));
    clean.Type = event.Type;
    clean.Frame = event.Frame;
    clean.ID = event.ID;
    const auto length = EventClass::EventLength[event.Type];
    if (length > sizeof(clean.Data)) return false;
    std::memcpy(&clean.Data, &event.Data, length);
    // Slot is only used for packed network traffic, not local play.
    if (clean.Type == EventClass::MEGAMISSION) clean.Data.MegaMission.Slot = 0;
    if (!writing) return !std::memcmp(&event, &clean, sizeof(event));
    std::memcpy(&event, &clean, sizeof(event));
    return true;
}

bool inspect(std::FILE* file, int length, bool writing)
{
    auto read = [&](auto& value) { return std::fread(&value, sizeof(value), 1, file) == 1; };
    int frame = 0;
    long offset = 0;
    while (offset < length) {
        int camera[2], count, team[2];
        unsigned recorded, actual = 0;
        if (!read(camera) || !read(count) || !read(recorded) || count < 0 ||
            count > (length - offset) / 4) return false;
        for (int i = 0; i < count; ++i) {
            unsigned target;
            if (!read(target)) return false;
            actual += target;
        }
        if (actual != recorded || !read(team)) {
            std::fprintf(stderr, "ra2: replay selection mismatch at frame %d (%u, expected %u)\n",
                         frame, actual, recorded);
            return false;
        }
        // Only the first frame of a multiplayer or skirmish session
        // omits its command count.
        count = 0;
        if (frame || Session.Type == GAME_NORMAL) {
            if (!read(count) || count < 0 || count > MAX_EVENTS * 128) return false;
        }
        for (int i = 0; i < count; ++i) {
            EventClass event;
            if (!read(event)) return false;
            if (!normalize(event, frame, writing)) {
                std::fprintf(stderr, "ra2: invalid replay order at frame %d (type %u, frame %u, house %u)\n",
                             frame, unsigned(event.Type), unsigned(event.Frame), unsigned(event.ID));
                return false;
            }
            if (writing && (std::fseek(file, -long(sizeof(event)), SEEK_CUR) ||
                            std::fwrite(&event, sizeof(event), 1, file) != 1 ||
                            std::fseek(file, 0, SEEK_CUR))) return false;
        }
        offset = std::ftell(file);
        if (offset < 0) return false;
        ++frame;
    }
    return frame > 0 && offset == length;
}

bool check_stream(const char* path, int length, bool writing)
{
    auto* file = std::fopen(path, writing ? "r+b" : "rb");
    if (!file) return false;
    const bool ok = inspect(file, length, writing);
    return !std::fclose(file) && ok;
}
}

Recording::~Recording()
{
    if (!active()) return;
    Session.RecordFile.Close();
    Session.Play = Session.Record = false;
    TrialOrderFilter = nullptr;
    TrialPlaybackClock = false;
    replay_camera = nullptr;
}

bool Recording::start(bool self_test, int chapter)
{
    const char* value = std::getenv("RA2_TRIAL_RECORD");
    if (!value || !*value) return true;
    if (chapter < 1 || chapter > 16 || active()) return false;
    size = position = ticks = pause_test = 0;
    test = self_test;
    early_exit = more = false;
    const bool read = !std::strcmp(value, "play");
    const bool network = Session.Type == GAME_IPX || Session.Type == GAME_NULL_MODEM;
    if ((!read && std::strcmp(value, "record")) || Session.Play || Session.Record || Frame ||
        (!network && Session.Type != GAME_NORMAL && Session.Type != GAME_SKIRMISH)) return false;
    // Save simulation settings independently of the viewer's clock.
    if (read && !network) {
        if (const auto* value = std::getenv("RA2_REPLAY_GAME_SPEED")) {
            if (*value < '0' || *value > '6' || value[1]) return false;
            Options.GameSpeed = *value - '0';
        }
        if (chapter == 1) {
            constexpr int rate_for_speed[] = {7, 7, 5, 4, 3, 2, 1};
            rate = rate_for_speed[std::clamp(Options.GameSpeed, 0, 6)];
        }
    } else if (!read && !network && chapter == 1) {
        auto* setting = std::fopen("RECORD.SPD", "wb");
        if (!setting) return false;
        bool ok = std::fputc('0' + Options.GameSpeed, setting) != EOF;
        if (Session.Type == GAME_NORMAL)
            ok = ok && std::fputc('0' + int(Scen->Difficulty), setting) != EOF;
        if (std::fclose(setting) || !ok) return false;
    }
    auto& file = Session.RecordFile;
    if (chapter == 1) std::strcpy(filename, "RECORD.BIN");
    else std::snprintf(filename, sizeof(filename), "RECORD%02d.BIN", chapter);
    if (!file.Set_Name(filename) || !file.Open(read ? FileClass::READ : FileClass::WRITE)) return false;
    // The generated scenarios initialize the seed and game type. Keep just
    // Do_Record_Playback and Queue_Record data, not the user's OptionsClass.
    mode = read ? Mode::play : Mode::record;
    TrialOrderFilter = network ? match_order : nullptr;
    camera = {};
    replay_camera = read ? &camera : nullptr;
    TrialPlaybackClock = read;
    Session.Play = read;
    Session.Record = !read;
    if (read) {
        size = file.Size();
        if (size <= 0 || !check_stream(filename, size, false)) return false;
        if (const auto* parts = std::getenv("RA2_REPLAY_PARTS")) more = chapter < std::atoi(parts);
    }
    return true;
}

void Recording::change_rate(int direction)
{
    if (playback() && !complete())
        rate = std::clamp(rate + direction, 0, int(std::size(rates)) - 1);
}

bool Recording::after_step()
{
    if (!active()) return true;
    auto& file = Session.RecordFile;
    int end = file.Seek(0, SEEK_CUR);
    if (!GameActive || end <= position || (playback() ? !Session.Play || end > size : !Session.Record) ||
        (playback() && (PlayerWins || PlayerLoses) && end != size)) {
        std::fprintf(stderr, "ra2: recording stream stopped at frame %d, offset %d\n", Frame, position);
        return false;
    }
    ++ticks;
    position = end;
    if (test) trace();
    return true;
}

bool Recording::finish()
{
    if (!active()) return true;
    const bool read = playback(), done = complete();
    const bool wrote = Session.Record;
    Session.RecordFile.Close();
    Session.Play = Session.Record = false;
    TrialOrderFilter = nullptr;
    TrialPlaybackClock = false;
    replay_camera = nullptr;
    mode = Mode::off;
    if (read) {
        std::printf("ra2: playback %s after %d steps\n", done ? "finished" : "stopped", ticks);
        return !test || done || early_exit;
    }
    // An immediate exit on a new map can precede the first Main_Loop.
    // Keep previous chapters. An empty stream has no commands to replay.
    if (!ticks && wrote && !position) {
        std::puts("ra2: stopped before first step");
        return true;
    }
    if (!ticks || !wrote || !check_stream(filename, position, true)) {
        std::fputs("ra2: could not finalize trial recording\n", stderr);
        return false;
    }
    std::printf("ra2: recorded %d steps\n", ticks);
    return true;
}

void Recording::draw(pixels::Canvas c, Panel layout, bool paused, const char* notice, bool ended) const
{
    if (!active()) return;
    const bool sidebar = layout == Panel::sidebar;
    const bool factory = layout != Panel::scout;
    using namespace pixels;
    auto frame_counter = [&](int y) {
        char buf[36];
        std::snprintf(buf, sizeof(buf), "FRAME %d", Frame);
        c.label(12, y, buf, paper, 1);
    };
    // The original sidebar has a credit label in the first 52 pixels
    // and a right-aligned balance. Keep the long camera hint below.
    const char* indicator = !playback() ? "REC" : camera.detached && !sidebar ? "V FOLLOW" : "REPLAY";
    c.label(sidebar ? 58 : 52, sidebar ? 3 : 4, indicator, playback() ? cyan : amber, 1);
    if (!playback() && TrialOrderFilter) return;
    if (sidebar) {
        if (Session.Type == GAME_NORMAL || playback()) {
            c.box(4, 101, c.width - 4, 54, dark);
            if (!complete() && !ended) c.label(12, 106, "SPACE PAUSE / PLAY", paper, 1);
            if (playback()) {
                if (complete()) c.label(12, 106, "REPLAY FINISHED", cyan, 1);
                c.label(12, 122, "F12 OR ESC TO LEAVE", paper, 1);
            } else if (!ended) {
                c.label(12, 122, "F6 DISK SAVE", paper, 1);
                c.label(12, 138, "F7 NAMED SAVE", muted, 1);
            }
        }
    }
    if (playback()) {
        const int top = sidebar ? c.height - 155 : factory ? 445 : 304;
        c.box(1, top, c.width-1, c.height-top, dark);
        const char* status = complete() ? "REPLAY FINISHED" : notice ? notice : paused ? "PAUSED" : "REPLAY";
        c.label(12, top + 8, status, amber, 1);
        c.box(12, top + 33, 142, 3, border);
        c.box(12, top + 33, int(142LL * position / size), 3, cyan);
        frame_counter(top + 52);
        if (!complete()) {
            char speed[16];
            std::snprintf(speed, sizeof(speed), "%d FPS", frames_per_second());
            c.label(108, top + 52, speed, cyan, 1);
            c.label(12, top + 70, "SPACE PAUSE / PLAY", paper, 1);
            c.label(12, top + 88, "+/- SPEED  . STEP", paper, 1);
        }
        c.label(12, top + 106, "F12 OR ESC TO LEAVE", paper, 1);
        c.label(12, top + 124, camera.detached ? "V FOLLOW RECORDING" : "ARROWS PAN VIEW",
                camera.detached ? cyan : muted, 1);
        return;
    }
    // Cover the whole options shortcut row in the production panel.
    const int top = sidebar ? c.height - 67 : factory ? 533 : 537;
    c.box(1, top, c.width-1, c.height-top, dark);
    // The solo factory already shows the pause key in its order panel.
    if (factory && Session.Type == GAME_NORMAL) frame_counter(top + 7);
    else c.label(12, top + 7, "SPACE PAUSE / PLAY", paper, 1);
    c.label(12, top + 28, "F12 STOP RECORDING", paper, 1);
    c.label(12, top + 49, notice ? notice : "NO LOAD OR RESTART", amber, 1);
}
} // namespace ra2::trial
