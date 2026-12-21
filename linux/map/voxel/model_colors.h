// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#include "always.h"
#include "_voxel.h"
#include "ccfile.h"
#include "palette.h"

namespace ra2::voxel {
using Lookup = unsigned char[MAX_PALETTE_LOOKUP_ENTRIES][VOXEL_PALETTE_SIZE];

inline bool load_colors(CCFileClass& geometry, const char* vpl, const char* unit_palette,
                        PaletteClass& palette, Lookup& lookup)
{
    RGBStruct colors[VOXEL_PALETTE_SIZE]{};
    VoxelPaletteLibrary library(colors, lookup);
    if (vpl) {
        CCFileClass light(vpl);
        if (!*vpl || !light.Is_Available() || library.Read_File(light) != 0) return false;
        // Fill missing levels with the brightest available table.
        for (int i = library.Header.LUTCount; i < MAX_PALETTE_LOOKUP_ENTRIES; ++i)
            std::memcpy(lookup[i], lookup[i-1], sizeof(lookup[i]));
    } else {
        // VoxelLibrary's load_file_palette option replaces the game's
        // global tables. Generate the same lookup for this model only.
        VoxelHeaderStruct header{};
        unsigned char remap[2]{};
        if (!geometry.Open(FileClass::READ) || geometry.Read(&header, sizeof(header)) != sizeof(header))
            return false;
        if (header.PaletteCount) {
            if (geometry.Read(remap, sizeof(remap)) != sizeof(remap) ||
                geometry.Read(colors, sizeof(colors)) != sizeof(colors)) return false;
        } else if (!unit_palette) return false;
        geometry.Close();
        library.Header.RemapStart = remap[0];
        library.Header.RemapEnd = remap[1];
    }
    if (unit_palette) {
        CCFileClass units(unit_palette);
        if (!units.Is_Available() || units.Size() != sizeof(colors) ||
            library.Read_Colors(units) != 0) return false;
        for (const auto& c : colors)
            if ((c.Red | c.Green | c.Blue) > 63) return false;
    }
    if (!vpl) library.Build_Lighting();
    // Theater .PAL files use VGA components. VPLs may already store
    // full eight-bit RGB values.
    int shift = 2;
    if (!unit_palette) {
        for (auto& c : colors)
            if ((c.Red | c.Green | c.Blue) > 63) shift = 0;
    }
    for (int i = 0; i < VOXEL_PALETTE_SIZE; ++i) {
        auto& c = colors[i];
        palette[i] = RGBClass(c.Red << shift, c.Green << shift, c.Blue << shift);
    }
    return true;
}
} // namespace ra2::voxel
