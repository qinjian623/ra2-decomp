// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class FileClass;
struct AudioStreamer;

// The owner keeps the file open until the game has shut the streamer down.
int AudioStreamerPlayOpenedWAV(AudioStreamer*, FileClass&);

namespace ra2::audio {
// Optional per-launch speech samples. Normal menu playback uses VoxClass's
// own filenames. The queue, priority and volume stay with the engine.
inline FileClass* (*voice_file)(const char* event, int side) = nullptr;
} // namespace ra2::audio
