// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>

class CCINIClass;

namespace ra2::voxel {
// Probe one resolved stem in the currently mounted game files. A usable
// body includes its motion and palette. Aircraft never attach extra parts.
struct ModelProbe {
    bool body = false;
    bool turret = false;
    bool barrel = false;
};
ModelProbe probe_model(const char* stem, bool aircraft);

class Vehicles {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Vehicles(const CCINIClass& choices);
    ~Vehicles();
    void report() const;
};
} // namespace ra2::voxel
