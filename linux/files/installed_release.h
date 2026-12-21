// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::files {
// Contents, rather than the installation path or region, identify the game
// version. Only the installed game owns a scope. Trials never select a release.
class InstalledRelease {
public:
    InstalledRelease();
    ~InstalledRelease();
    InstalledRelease(const InstalledRelease&) = delete;
    InstalledRelease& operator=(const InstalledRelease&) = delete;
    bool steam() const { return selected; }

private:
    bool selected = false;
};

// Return the installed game's version while its files remain the ones checked
// on entry. The disk edition gets its version from the original system API.
bool steam_version(unsigned& version);
}
