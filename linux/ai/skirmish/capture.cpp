// SPDX-License-Identifier: GPL-3.0-or-later
#include "capture.h"
#include "view.h"
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_rect.h"
#include "_tactica.h"
#include "tactical.h"
#include "house.h"
#include "scenario.h"
#include "techno.h"
#include "unit.h"
#include "unittype.h"

namespace ra2::bot {
namespace {
constexpr int width = 800, height = 600, stride = width * 2;
}

bool Capture::attach(int pipe)
{
    if (pipe == -1)
        return ra2_ddraw_set_output(VisibleRect.Width, VisibleRect.Height, nullptr, nullptr, nullptr);
    struct stat info;
    if (pipe < 3 || fstat(pipe, &info) || !S_ISFIFO(info.st_mode) ||
        VisibleRect.Width != width || VisibleRect.Height != height) return false;
    std::signal(SIGPIPE, SIG_IGN);
    fd = pipe;
    pixels.resize(stride * height);
    return ra2_ddraw_set_output(width, height, present, nullptr, this);
}

Capture::~Capture()
{
    if (fd >= 0) {
        ra2_ddraw_set_output(width, height, nullptr, nullptr, nullptr);
        close(fd);
    }
}

// A game tick may submit several rectangles. Only keep the last full surface.
int Capture::present(void* user, const void* pixels, int w, int h, int pitch, const Ra2Region*, int)
{
    auto& sink = *static_cast<Capture*>(user);
    if (w != width || h != height || pitch < stride) return 0;
    const auto* data = static_cast<const unsigned char*>(pixels);
    for (int y = 0; y < h; ++y)
        std::memcpy(sink.pixels.data() + y * stride, data + y * pitch, stride);
    sink.fresh = true;
    return 1;
}

void Capture::follow(int home, const std::string& name)
{
    // Aircraft discovery can depend on the tactical viewport. Move the
    // camera identically with and without the optional video encoder.
    if (Frame < 1) return;
    // Start on the base, then follow the advancing group from the human seat.
    const Coord start = Scen->Get_Waypoint_Coord(home);
    const Coord other = Scen->Get_Waypoint_Coord(!home);
    Coord aim = start;
    const bool focused = !name.empty() && camera_point(name, selected, aim);
    if (!focused && Frame >= 750) {
        Coord total(0, 0, 0);
        int weight = 0;
        for (int i = 0; i < Technos.Count(); ++i) {
            const auto* u = Technos[i];
            if (!u || u->House != PlayerPtr || !u->IsActive || u->IsInLimbo || u->Strength <= 0 ||
                (u->Fetch_RTTI() != RTTI_UNIT && u->Fetch_RTTI() != RTTI_INFANTRY) ||
                !u->Is_Weapon_Equipped()) continue;
            if (u->Fetch_RTTI() == RTTI_UNIT && static_cast<const UnitClass*>(u)->Class->Harvester) continue;
            const auto pos = u->Center_Coord();
            int w = pos.Distance_To(other) < pos.Distance_To(start) ? 6 : 1;
            if (u->Get_Mission() == MISSION_ATTACK) w *= 6;
            total.X += w * pos.X;
            total.Y += w * pos.Y;
            total.Z += w * pos.Z;
            weight += w;
        }
        if (weight) {
            aim = total / weight;
            // Keep the leading edge of the fight clear of the sidebar.
            aim.X += std::clamp((other.X - aim.X) / 2, -768, 768);
            aim.Y += std::clamp((other.Y - aim.Y) / 2, -768, 768);
        }
    }
    auto current = TacticalMap->Get_Tactical_Position();
    auto target = TacticalMap->Coord_To_Pixel_Absolute(aim);
    auto pan = [](int diff) { return std::clamp(diff / 12, -15, 15); };
    const int dx = pan(target.X - current.X), dy = pan(target.Y - current.Y);
    if (dx || dy) TacticalMap->Set_Tactical_Position(Point2D(current.X + dx, current.Y + dy));
}

bool Capture::write_frame(bool consume)
{
    if (fd < 0) return true;
    if (!fresh) return false;
    if (consume) fresh = false;
    size_t offset = 0;
    while (offset < pixels.size()) {
        const auto n = ::write(fd, pixels.data() + offset, pixels.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        offset += n;
    }
    return true;
}
} // namespace ra2::bot
