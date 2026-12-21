// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <iosfwd>
#include <memory>
class Surface;

namespace ra2::objects {
class FieldScenery {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    FieldScenery(const char* theater, std::istream& cells);
    ~FieldScenery();
    // Resolve missing images only, in order of directory preference.
    bool missing() const;
    void load(Surface& target);
    bool attach(unsigned chapter);
    void report(unsigned chapter) const;
    static void select(unsigned chapter);
};
}
