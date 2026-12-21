// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdio>
#include <cstring>
#include <string>
#include "always.h"
#include "audsrc.h"
#include "ccfile.h"
#include "ccini.h"
#include "csf.h"
#include "ra2_wide.h"
#include "stringtable.h"

namespace ra2::audio {
inline bool load_catalog(CCINIClass& ini, const char* expansion, const char* classic)
{
    // Only a missing expansion file should select its earlier counterpart.
    CCFileClass file(expansion);
    if (!file.Is_Available(0) && (!file.Set_Name(classic) || !file.Is_Available(0))) return false;
    return ini.Load(file, false, false);
}

inline bool load_themes(CCINIClass& ini)
{
    return load_catalog(ini, "THEMEMD.INI", "THEME.INI");
}

inline std::string theme_file(CCINIClass& ini, const char* name)
{
    char sound[256]{};
    if (!name || !*name || !ini.Get_String(name, "Sound", "", sound, sizeof(sound))) return {};
    const char* first = sound + std::strspn(sound, "$#");
    return *first ? std::string(first) + ".WAV" : std::string();
}

inline std::string theme_title(CCINIClass& ini, const char* name)
{
    // Leave the section name visible when the active CSF lacks a translation.
    if (!name || !*name) return {};
    char label[sizeof(CSFLabel::Name) + 1]{};
    const int count = ini.Get_String(name, "Name", "", label, sizeof(label));
    if (count <= 0 || count >= int(sizeof(CSFLabel::Name))) return {};
    const auto* title = StringTable::FindString(label);
    char text[256]{};
    return title && ra2_wide_to_mb(title, -1, text, sizeof(text)) > 1 ? text : "";
}

namespace detail {
inline bool supported(const AudioFormat& format, int bytes)
{
    if (bytes <= 0 || format.Rate <= 0 || format.Rate > 192000 ||
        (format.Channels != 1 && format.Channels != 2)) return false;
    if (format.Compression == AUDIO_COMPRESS_IMA_ADPCM)
        return format.BlockSize > 4 * format.Channels && format.BlockSize <= bytes;
    return format.Compression == AUDIO_COMPRESS_NONE &&
           (format.SampleWidth == 1 || format.SampleWidth == 2) &&
           bytes % (format.SampleWidth * format.Channels) == 0;
}
} // namespace detail

// On success leave the open reader at the first byte of sample data.
inline bool wave_payload(CCFileClass& file, AudioFormat& format, int& bytes)
{
    AudioFormatInit(&format);
    if (!file.Is_Open() || !AudioFormatReadWaveFile(&file, &format, &bytes) ||
        !detail::supported(format, bytes) || format.BytesPerSecond <= 0) return false;
    const int position = file.Seek(0, SEEK_CUR);
    const int size = file.Size();
    return position > 0 && position <= size && bytes <= size - position;
}

// The caller owns the open file. Rewind even on failure, so another reader
// can start at the RIFF header without reopening a packed track.
inline bool validate_wave(CCFileClass& file, int& seconds)
{
    seconds = 0;
    if (!file.Is_Open()) return false;
    AudioFormat format{};
    int bytes = 0;
    const bool valid = wave_payload(file, format, bytes);
    if (file.Seek(0, SEEK_SET) != 0 || !valid) return false;
    // Match ThemeClass::Scan, including the engine's IMA byte rate.
    seconds = int(AudioFormatTime(&format, bytes) / SECONDS(1));
    return true;
}
} // namespace ra2::audio
