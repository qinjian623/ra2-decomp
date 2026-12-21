// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

namespace ra2::game {
// There is one game session in a process. The engine's SAVEGAME event is
// delivered to this object while the generated multiplayer trial is live.
class LanSave {
    enum class Phase { idle, requested, drain, write, confirm, publish, verify, finish, failed };
    enum class Vote : int { request = 1, drained, busy, ready, published, cancel };
    Phase phase = Phase::idle;
    int seats = 0, local = 0, since = 0, saved = 0, speed = 0;
    unsigned checksum = 0, votes = 0;
    unsigned char original_length = 0;
    bool staged = false, retry = false;
    const char* notice = nullptr;
    bool all_present() const;
    void receive(int seat, Vote vote);
    bool send(Vote vote);
    void cancel();
public:
    LanSave() = default;
    ~LanSave();
    LanSave(const LanSave&) = delete;
    LanSave& operator=(const LanSave&) = delete;
    bool setup(int players, int seat, bool load);
    static LanSave* current();
    bool input(const MSG& msg);
    const char* message();
    void after_frame();
    bool busy() const { return phase != Phase::idle; }
    bool verifying() const { return phase == Phase::verify; }
    bool restoring() const { return saved > 0; }
    int saved_frame() const { return saved; }
    unsigned rules(unsigned value) const;
    bool restore();
};
} // namespace ra2::game
