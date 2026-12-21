// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace ra2::files {
// A member may be part of another MIX, including one already held in RAM.
// Both pointers are borrowed. The caller must keep the archive mounted.
struct MixMember {
    const char* file = nullptr;
    char* memory = nullptr;
    int start = 0, length = 0;
};

// Movie decoders need a seekable file. CCFileClass can also use memory.
bool find_mix_member(const char* name, MixMember& member, bool use_cache);
}
