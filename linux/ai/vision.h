// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <iosfwd>
#include <unordered_map>
#include <vector>

class TechnoClass;

namespace ra2::ai {
// One instance per ground trial. Refresh after every engine frame, including
// frames between policy decisions, so a lost contact cannot keep its UID.
struct Vision {
    void refresh();
    void write_geometry(std::ostream& out) const;
    void write(std::ostream& out) const;
    void write_world(std::ostream& out, bool terrain, bool neutral = false) const;

    TechnoClass* own(int uid) const;
    TechnoClass* contact(int uid) const;
    bool on_map(int x, int y) const;
    bool visible(int x, int y) const;

private:
    struct Handle {
        int uid = 0;
        bool mine = false, present = false;
    };
    struct Tile {
        int x, y;
        int height = 0, land = 0;
    };
    int next_uid = 1;
    std::unordered_map<int, Handle> handles; // Engine IDs stay private.
    std::vector<Tile> cells;
    void write_map(std::ostream& out, bool labels, bool terrain) const;
    TechnoClass* lookup(int uid, bool mine) const;
};
} // namespace ra2::ai
