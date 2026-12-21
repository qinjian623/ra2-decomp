// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <string>

class Surface;
class CCINIClass;

namespace ra2::objects {
// One [UnitArt] choice with default shadows. The caller resolves the RULES
// alias and mounts the local archives. Empty filenames mean no usable sheet.
struct SpriteProbe {
    std::string image, buildup, cameo, foundation;
    int frames = 0, stages = 0;
    bool shadow = false, ready = false, guard = false, walk = false, fire = false;
};
SpriteProbe probe_sprite(const CCINIClass& art, const char* section, bool infantry);
std::string probe_cameo(const CCINIClass& art, const char* section);

class TrialArt {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    TrialArt(Surface& target, const CCINIClass& choices, const CCINIClass& art);
    ~TrialArt();
    void report() const;
};
} // namespace ra2::objects
