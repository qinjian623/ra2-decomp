// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <memory>
#include "always.h"
#include "globals.h"
#include "_surface.h"
#include "_palette.h"
#include "dsurface.h"
#include "house.h"
#include "scheme.h"
#include "convert.h"

namespace ra2::objects {
// Keep one colour table per player and local palette. Building and infantry images
// share the UNIT palette. Each voxel model can have its own palette.
struct HousePaint {
    PaletteClass palette;
    struct Paint {
        std::unique_ptr<ConvertClass> converter;
        std::array<RGBClass,16> remap;
        int levels = 0;
    };
    // The trials can assign two extra slots to Neutral and Special.
    std::array<Paint,MAX_PLAYERS+2> paint;

    ConvertClass* colors(const HouseClass& house)
    {
        if (unsigned(house.HeapID) >= paint.size() || house.Scheme < 0 ||
            house.Scheme >= ColorSchemes.Count() || !ColorSchemes[house.Scheme]) return nullptr;
        const auto& scheme = *ColorSchemes[house.Scheme];
        auto& slot = paint[house.HeapID];
        // A load can replace the schemes, including their converters. Keep
        // only the sixteen colors, and rebuild if the house changed sides.
        std::array<RGBClass,16> remap;
        for (int i = 0; i < 16; ++i) remap[i] = scheme.Palette[i+16];
        if (!slot.converter || slot.remap != remap || slot.levels != scheme.IntensityLevels) {
            PaletteClass local = palette;
            for (int i = 0; i < 16; ++i) local[i+16] = remap[i];
            slot.remap = remap;
            slot.levels = scheme.IntensityLevels;
            slot.converter = std::make_unique<ConvertClass>(local,GamePalette,*VisibleSurface,slot.levels);
        }
        return slot.converter.get();
    }
};
} // namespace ra2::objects
