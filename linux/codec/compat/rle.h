// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Private declarations for src/rle.cpp. The original methods require trusted
// buffers. Use sprite_rle.h for file input.
class RLEEngine {
public:
    int Compress(const void*, void*, int) const;
    int Decompress(const void*, void*, int) const;
    int Line_Compress(const void*, void*, int) const;
    int Line_Decompress(const void*, void*) const;
};
