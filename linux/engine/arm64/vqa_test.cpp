// SPDX-License-Identifier: GPL-3.0-or-later
#include "vqalib/vqaplayp.h"
#include <cstdio>

static bool check_frames(VQAHandle *handle, const unsigned short *pixels)
{
    const auto *movie = reinterpret_cast<VQAHandleP *>(handle);
    // FORM prefix, VQHD and FINF with six four-byte offsets.
    if (movie->NumFrames != 6 || movie->ImageWidth != 16 || movie->ImageHeight != 16 ||
        !movie->Foff || VQAFRAME_OFFSET(movie->Foff[0]) != 94) return false;
    constexpr unsigned short colors[] = {0x7c00, 0x03e0, 0x001f, 0x7fff};
    constexpr unsigned char indices[] = {0, 1, 2, 255};
    for (int i = 0; i < 6; ++i) {
        if (VQA_Play(handle, VQAMODE_WALK, 0) != i) return false;
        const auto expected = movie->ColorMode ? colors[i % 4] : indices[i % 4];
        for (int j = 0; j < 256; ++j) {
            const auto value = movie->ColorMode ? pixels[j] :
                reinterpret_cast<const unsigned char *>(pixels)[j];
            if (value != expected) return false;
        }
    }
    return true;
}

int main()
{
    const char *names[] = {"base.vqa", "indexed.vqa", "packed.vqa", "runs.vqa"};
    for (const char *name : names) {
        unsigned short pixels[256]{};
        VQAConfig config{};
        VQA_DefaultConfig(&config);
        config.TimerCallback = [](VQAHandle *) { return 0ul; };
        config.RefreshRate = 60;
        config.OptionFlags = VQAOPTF_STEP;
        config.DrawFlags = VQACFGF_NOSKIP;
        config.ImageBuf = reinterpret_cast<unsigned char *>(pixels);
        VQAHandle *handle = nullptr;
        const long result = VQA_Open(name, &config, &handle);
        const bool ok = result == VQAERR_NONE && handle && check_frames(handle, pixels);
        if (handle) VQA_Close(handle);
        if (!ok) {
            std::fprintf(stderr, "VQA frames failed for %s (open returned %ld)\n", name, result);
            return 1;
        }
    }
    std::puts("VQA decoded 24 frames across four encodings");
}
