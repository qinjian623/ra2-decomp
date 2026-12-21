// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class BuildingClass;
class InfantryClass;
class ConvertClass;
class ShapeSet;

namespace ra2::objects {
// Local art is borrowed only while drawing. Game types still own their
// original images and never serialize a pointer into this display cache.
struct LocalFrame {
    const ShapeSet* shape;
    ConvertClass* drawer;
    int frame;
    bool shadow;
};
struct Cameo {
    const ShapeSet* shape;
    ConvertClass* drawer;
    const unsigned short* pixels; // 60 x 48, RGB565
};

inline LocalFrame (*infantry_frame)(const InfantryClass&, int) = nullptr;
inline LocalFrame (*building_frame)(const BuildingClass&, bool, int, int) = nullptr;
inline const Cameo* (*find_cameo)(const char*) = nullptr;
inline const Cameo* cameo(const char* type)
{
    return find_cameo && type ? find_cameo(type) : nullptr;
}
} // namespace ra2::objects
