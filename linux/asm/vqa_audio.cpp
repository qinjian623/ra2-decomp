// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

// Compressed VQA sample decoders from src/vqa_uncomp.asm and src/vqa_sos.asm.
#include "vqalib/cmp.h"

namespace {
using Byte = unsigned char;
using Size = decltype(VQA_LCW_Uncompress(nullptr, nullptr, 0));
using AudioSize = decltype(AudioUnzap(nullptr, nullptr, 0));

int clamp(int n, int low, int high)
{
    return n < low ? low : n > high ? high : n;
}

constexpr int Steps[] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
    3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493,
    10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767
};
constexpr int Changes[] = {-1, -1, -1, -1, 2, 4, 6, 8};
} // namespace

extern "C" AudioSize AudioUnzap(void *source, void *destination, AudioSize size)
{
    if (!source || !destination || size <= 0)
        return 0;
    constexpr int delta4[] = {-9, -8, -6, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 8};
    const auto *src = static_cast<const Byte *>(source);
    auto *out = static_cast<Byte *>(destination);
    auto *end = out + size;
    Byte sample = 0x80;
    while (out < end) {
        const unsigned op = *src++;
        const unsigned count = (op & 63) + 1;
        if (op >= 0xc0) {
            for (unsigned i = 0; i < count && out < end; ++i)
                *out++ = sample;
        } else if (op >= 0xa0) {
            // Signed five-bit deltas wrap. The shorter deltas saturate.
            sample = static_cast<Byte>(sample + int(op & 15) - int(op & 16));
            *out++ = sample;
        } else if (op >= 0x80) {
            for (unsigned i = 0; i < count && out < end; ++i)
                *out++ = sample = *src++;
        } else {
            const unsigned bits = op >= 0x40 ? 4 : 2;
            for (unsigned i = 0; i < count && out < end; ++i) {
                unsigned encoded = *src++;
                for (unsigned n = 0; n < 8 && out < end; n += bits) {
                    const int d = bits == 4 ? delta4[encoded & 15] : int(encoded & 3) - 2;
                    *out++ = sample = static_cast<Byte>(clamp(sample + d, 0, 255));
                    encoded >>= bits;
                }
            }
        }
    }
    return src - static_cast<const Byte *>(source);
}

extern "C" void VQA_sosCODECInitStream(_VQA_SOS_COMPRESS_INFO *state)
{
    *state = {};
}

extern "C" void VQA_sosCODECDecompressData(void *source, void *dest, unsigned short bits,
    unsigned short channels, Size bytes, _VQA_SOS_COMPRESS_INFO *state)
{
    // VQA stores the left and right planes separately. The output is
    // interleaved 16-bit PCM. The stream state survives across chunks.
    if (bits != 16 || (channels != 1 && channels != 2) || !bytes)
        return;
    const auto frames = bytes / (2 * channels);
    for (unsigned channel = 0; channel < channels; ++channel) {
        const auto *src = static_cast<const Byte *>(source) + channel * (bytes / 8);
        auto &prediction = channel ? state->dwPredicted2 : state->dwPredicted;
        auto &offset = channel ? state->wIndex2 : state->wIndex;
        int sample = static_cast<short>(prediction);
        // wIndex is a byte displacement into the 16-word SOS index rows.
        int index = clamp(offset / 32, 0, 88);
        for (Size i = 0; i < frames; ++i) {
            const unsigned token = (src[i / 2] >> ((i & 1) * 4)) & 15;
            const int step = Steps[index];
            int delta = step >> 3;
            if (token & 1) delta += step >> 2;
            if (token & 2) delta += step >> 1;
            if (token & 4) delta += step;
            sample = clamp(sample + (token & 8 ? -delta : delta), -32768, 32767);
            index = clamp(index + Changes[token & 7], 0, 88);
            auto *out = static_cast<Byte *>(dest) + 2 * (i * channels + channel);
            out[0] = static_cast<Byte>(sample);
            out[1] = static_cast<Byte>(static_cast<unsigned short>(sample) >> 8);
        }
        prediction = sample;
        offset = static_cast<short>(index * 32);
    }
}
