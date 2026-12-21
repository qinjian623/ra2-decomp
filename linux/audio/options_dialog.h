// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <windows.h>
#include "library.h"

namespace ra2::audio {
// Own one instance per IDD_SOUND_OPTIONS_DIALOG. The caller supplies a
// DWL_USER result pointer and persists Options only when applied is true.
class OptionsDialog {
public:
    static constexpr int resource = 184, save = 1670, previous = 3100, next = 3101;
    static constexpr int music = 3102, sound = 3103, voice = 3104;
    static INT_PTR CALLBACK process(HWND, UINT, WPARAM, LPARAM);

    OptionsDialog() = default;
    ~OptionsDialog();
    OptionsDialog(const OptionsDialog&) = delete;
    OptionsDialog& operator=(const OptionsDialog&) = delete;

    bool populate(HWND);
    void poll(); // Includes Library::poll().
    bool applied = false;

private:
    HWND window = nullptr;
    Library* library = nullptr;
    std::array<float, 3> original{};
    Kind category = Kind::music;
    int preview = -1;
    bool command(int id, int notification);
    void select(Kind);
    void play(int row);
    void stop();
    void finish(bool apply);
};
} // namespace ra2::audio
