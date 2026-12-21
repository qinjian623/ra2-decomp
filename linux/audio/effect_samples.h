// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "theme_tracks.h"
#include "audbag.h"

namespace ra2::audio {
// Leave room for other simultaneous effects in the engine's 1 MiB cache.
constexpr int effect_limit = 512 * 1024;

inline bool effect_name(const char* name)
{
    return name && *name && std::strlen(name) <= sizeof(AudioIDXEntry::Name) && !std::strpbrk(name, "/\\:");
}

// Make the engine see exactly the same format in the preview and in a game.
// Success leaves the file positioned at the first sample after the RIFF chunks.
inline bool open_effect(CCFileClass& file, AudioIDXEntry& entry)
{
    AudioFormat format{};
    int bytes = 0;
    if (!file.Open(FileClass::READ) || !wave_payload(file, format, bytes) || bytes > effect_limit) return false;
    entry.Size = bytes;
    entry.SampleRate = format.Rate;
    entry.Flags = format.Channels == 2 ? 1 : 0;
    if (format.Compression == AUDIO_COMPRESS_IMA_ADPCM) {
        entry.Flags |= 8;
        entry.ChunkSize = format.BlockSize;
    } else {
        entry.Flags |= format.SampleWidth == 2 ? 6 : 2;
        entry.ChunkSize = 0;
    }
    return true;
}
} // namespace ra2::audio
