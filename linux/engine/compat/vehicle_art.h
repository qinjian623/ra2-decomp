// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "point.h"
#include "rect.h"

class HouseClass;
class UnitClass;
class UnitTypeClass;
class ConvertClass;
struct VoxelDataStruct;

namespace ra2::voxel {
// The renderer borrows these parts only while drawing one vehicle or aircraft.
// Do not write pointers or presentation flags to the saved UnitTypeClass.
struct VehicleParts {
    VoxelDataStruct& body;
    VoxelDataStruct& turret;
    VoxelDataStruct& barrel;
    ConvertClass* colors;
};
inline const VehicleParts* current_parts = nullptr;
inline bool (*draw_vehicle)(UnitClass&, const UnitTypeClass&, const Point2D&, const Rect&, int) = nullptr;

// The aircraft renderer supplies the original flight and shadow matrices.
// Release the local palette before any other draw, including the base class.
struct AircraftDraw {
    AircraftDraw() = default;
    AircraftDraw(const AircraftDraw&) = delete;
    AircraftDraw& operator=(const AircraftDraw&) = delete;
    const VehicleParts* parts = nullptr;
    void (*finish)() = nullptr;
    ~AircraftDraw() { if (finish) finish(); }
};
inline void (*select_aircraft)(AircraftDraw&, const HouseClass&, const char*) = nullptr;
} // namespace ra2::voxel
