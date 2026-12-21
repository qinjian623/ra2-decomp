// SPDX-License-Identifier: GPL-3.0-or-later
// Save each local view at the end of the same, fully executed game tick.
#include "lan_save.h"
#include "trial_record.h"
#include "trial_slots.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "house.h"
#include "conquer.h"
#include "event.h"
#include "goptions.h"
#include "queue.h"
#include "saveload.h"
#include "savever.h"
#include "session.h"
#include <cstdio>
#include <string>

extern void (*TrialSaveGame)(int, int);
extern unsigned int DAT_00AC51FC;

namespace ra2::game {
namespace {
LanSave* active;
constexpr char disk[] = "trial.disk";

// Transport and timing packets keep coming during a save. Never discard a
// command which changes the game in order to make a checkpoint.
bool pending_orders()
{
    for (int i = 0; i < OutList.Count; ++i)
        if (trial::match_order(OutList[i])) return true;
    for (int i = 0; i < DoList.Count; ++i)
        if (!DoList[i].IsExecuted && trial::match_order(DoList[i])) return true;
    return false;
}
} // namespace

LanSave* LanSave::current()
{
    return active;
}

LanSave::~LanSave()
{
    if (active == this) {
        TrialSaveGame = nullptr;
        EventClass::EventLength[EventClass::SAVEGAME] = original_length;
        active = nullptr;
        cancel();
    }
}

bool LanSave::setup(int players, int seat, bool load)
{
    if (active || players < 2 || players > 8 || seat < 0 || seat >= players) return false;
    seats = players;
    local = seat;
    if (load) {
        std::string info;
        if (trial::store_command("lan-read", nullptr, &info) ||
            std::sscanf(info.c_str(), "%d-%u-%d", &saved, &checksum, &speed) != 3 ||
            saved < 1 || speed < 0 || speed > 6) return false;
        SaveVersionInfo version;
        if (!Get_Savefile_Info(disk, &version) || version.Get_Game_Type() != Session.Type ||
            version.Get_Internal_Version() != ExpectedGameVersion) return false;
    }
    active = this;
    // Only this Linux lobby protocol sends the vote in General.Value.
    // Keep the original event format for other sessions and recordings.
    auto& length = EventClass::EventLength[EventClass::SAVEGAME];
    original_length = length;
    length = sizeof(int);
    TrialSaveGame = [](int id, int value) { active->receive(id, Vote(value)); };
    return true;
}

unsigned LanSave::rules(unsigned value) const
{
    // The normal lobby already compares the local map and rules. Also
    // compare the frame and the simulation checksum, never the local view.
    if (!restoring()) return value;
    return ((value ^ checksum) * 16777619u ^ unsigned(saved)) * 16777619u ^ unsigned(speed);
}

bool LanSave::restore()
{
    if (!Load_Game(disk) || Frame != saved || !all_present() || PlayerPtr != Houses[local]) return false;
    Options.GameSpeed = speed;
    Session.LoadGame = true;
    Session.EmergencySave = false;
    std::printf("ra2: restored seat %d at frame %d, speed %d\n", local + 1, Frame, speed);
    notice = "NETWORK GAME LOADED";
    return true;
}

bool LanSave::all_present() const
{
    if (Session.NumPlayers != seats || Houses.Count() < seats) return false;
    for (int i = 0; i < seats; ++i) {
        const auto* side = Houses[i];
        if (!side->IsHuman || side->IsDefeated || side->IsToDie) return false;
    }
    return true;
}

bool LanSave::send(Vote vote)
{
    return OutList.Add(EventClass(PlayerPtr->HeapID, (unsigned char)EventClass::SAVEGAME, int(vote)));
}

bool LanSave::input(const MSG& msg)
{
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_F6) {
        if (phase == Phase::idle && !(msg.lParam & (1u << 30))) {
            if (!local && all_present() && send(Vote::request)) {
                phase = Phase::requested;
                since = Frame;
                notice = "SAVING NETWORK GAME";
            } else {
                notice = local ? "HOST CAN SAVE" :
                    all_present() ? "NETWORK SAVE FAILED" : "ALL PLAYERS MUST BE ACTIVE";
            }
        }
        return true;
    }
    if (msg.message == WM_KEYUP && msg.wParam == VK_F6) return true;
    // Commands after the snapshot can run while we wait for disk writes
    // on other clients. Keep accepting input if one of them cannot save.
    if (phase != Phase::drain && phase != Phase::write) return false;
    // Let releases through. Escape and F12 still disconnect normally.
    return (msg.message == WM_KEYDOWN && msg.wParam != VK_ESCAPE && msg.wParam != VK_F12) ||
           msg.message == WM_LBUTTONDOWN || msg.message == WM_RBUTTONDOWN ||
           msg.message == WM_LBUTTONDBLCLK || msg.message == WM_RBUTTONDBLCLK;
}

const char* LanSave::message()
{
    auto* result = notice;
    notice = nullptr;
    return result;
}

void LanSave::receive(int seat, Vote vote)
{
    if (seat < 0 || seat >= seats) return;
    if (phase == Phase::idle || phase == Phase::requested) {
        if (seat != 0 || vote != Vote::request || !all_present()) return;
        // Place a marker after each player's existing orders.
        since = Frame;
        votes = 0;
        retry = false;
        phase = send(Vote::drained) ? Phase::drain : Phase::failed;
        notice = "SAVING NETWORK GAME";
        return;
    }
    if (vote == Vote::cancel) {
        phase = Phase::failed;
        return;
    }
    if (phase == Phase::drain && vote != Vote::drained) return;
    if (phase == Phase::confirm && vote != Vote::ready && vote != Vote::busy) return;
    if (phase == Phase::verify && vote != Vote::published) return;
    if (phase != Phase::drain && phase != Phase::confirm && phase != Phase::verify) return;
    retry |= vote == Vote::busy;
    votes |= 1u << seat;
    if (votes != (1u << seats) - 1) return;
    votes = 0;
    if (phase == Phase::verify) phase = Phase::finish;
    else if (phase == Phase::drain || retry) {
        // Production can enqueue PLACE while keyboard input is paused.
        // Retry on the same frame everywhere, never just on the busy peer.
        if (retry) std::printf("ra2: waiting for pending orders at frame %d\n", Frame);
        phase = Phase::write;
        retry = false;
    } else phase = Phase::publish;
}

void LanSave::cancel()
{
    if (phase != Phase::idle) std::fprintf(stderr, "ra2: LAN save cancelled, seat %d at %d\n", local + 1, Frame);
    if (staged && trial::store_command("lan-cancel"))
        std::fprintf(stderr, "ra2: could not restore the previous LAN save for seat %d\n", local + 1);
    staged = false;
    phase = Phase::idle;
    notice = "NETWORK SAVE FAILED";
}

void LanSave::after_frame()
{
    if (phase == Phase::idle) return;
    if (phase == Phase::failed || Frame - since > 240 || !all_present()) {
        cancel();
        return;
    }
    if (phase == Phase::write) {
        // Execute_DoList has returned. A retry may replace a temporary
        // archive but never the previous confirmed save.
        Vote reply = Vote::cancel;
        if (pending_orders()) {
            reply = Vote::busy;
        } else {
            char stamp[64];
            std::snprintf(stamp, sizeof(stamp), "%d-%u-%d", Frame, DAT_00AC51FC, int(Options.GameSpeed));
            std::fflush(stdout);
            if (Save_Game(disk, L"Network") && !trial::store_command("lan-stage", stamp)) {
                staged = true;
                reply = Vote::ready;
                std::printf("ra2: staged seat %d at %s\n", local + 1, stamp);
            }
        }
        phase = send(reply) ? Phase::confirm : Phase::failed;
    } else if (phase == Phase::publish) {
        // Keep the first archive until every rename succeeds.
        const bool written = staged && !trial::store_command("lan-publish");
        phase = send(written ? Vote::published : Vote::cancel) ? Phase::verify : Phase::failed;
    } else if (phase == Phase::finish) {
        // All seats already have the new save. A local rotation error only
        // affects the previous entry, never vote to cancel the new frame.
        const bool backup_error = trial::store_command("lan-finish") != 0;
        if (backup_error)
            std::fprintf(stderr, "ra2: saved seat %d but could not finalize its previous LAN save\n", local + 1);
        staged = false;
        phase = Phase::idle;
        notice = backup_error ? "SAVED. CHECK BACKUP" : "NETWORK GAME SAVED";
        std::printf("ra2: committed seat %d at frame %d\n", local + 1, Frame);
    }
}
} // namespace ra2::game
