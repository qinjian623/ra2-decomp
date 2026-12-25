// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 ra2-decomp contributors
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// Derived from Electronic Arts source code; EA's GPL Section 7 terms apply (COPYING.md).

// Portable equivalents of detproc.asm, cmathstuff.asm and smartdeform_.asm.
#include <fenv.h>
#include <time.h>
#include "iso_state.h"

extern "C" {
int DeformPointWidth, DeformPointHeight, DeformPointXAdd, DeformPointYAdd;

// The game interprets CPUType as an x86 family. Zero selects the system
// timer and the portable draw paths instead of claiming x86 features.
char CPUType, CPUModel;
char VendorID[64] = "Apple ARM64";
unsigned char UseMMX, HasCMOV, UseCMOV;

bool Detect_MMX_Availability()
{
    CPUType = CPUModel = UseMMX = 0;
    return UseMMX;
}

bool Detect_CMOV_Availability()
{
    HasCMOV = UseCMOV = 0;
    return HasCMOV;
}

extern int FPU_FLAG;
void set_control_word()
{
    // Preserve the engine's x87 representation of the rounding direction
    // without changing the process-wide arithmetic environment.
    const int mode = fegetround();
    const unsigned rc = mode == FE_DOWNWARD ? 1 : mode == FE_UPWARD ? 2 :
                        mode == FE_TOWARDZERO ? 3 : 0;
    FPU_FLAG = 0x037f | (rc << 10);
}

unsigned Get_CPU_Clock(unsigned &high)
{
    // QueryPerformanceFrequency in linux/sync/timers.cpp uses microseconds.
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    const auto ticks = now.tv_sec * 1000000ULL + now.tv_nsec / 1000;
    high = static_cast<unsigned>(ticks >> 32);
    return static_cast<unsigned>(ticks);
}

// src/isoasm.asm compares the low 16 bits of the proposed depth strictly.
// The high byte of the remap entry chooses a palette, the low byte is
// replaced by the source pixel. All five pointers advance even on a miss.
void Iso_Blit_Asm2(IsoBlitState *s)
{
    if (s->SpanWidth <= 0 || s->SpanHeight <= 0)
        return;
    for (int y = 0; y < s->SpanHeight; ++y) {
        for (int x = 0; x < s->SpanWidth; ++x) {
            const auto color = s->SrcPixel[x];
            if (!color)
                continue;
            const auto z = static_cast<unsigned short>(s->BaseDepth + s->SrcDepth[x]);
            if (z < s->DepthPtr[x]) {
                s->DepthPtr[x] = z;
                const unsigned bank = s->LightRemap[s->AlphaPtr[x]] & 0xff00u;
                s->DestPtr[x] = s->PixelTranslate[bank | color];
            }
        }
        s->SrcPixel += s->SpanWidth + s->ImageRowStep;
        s->SrcDepth += s->SpanWidth + s->ImageRowStep;
        s->DepthPtr += s->SpanWidth + s->DepthWidth;
        s->AlphaPtr += s->SpanWidth + s->AlphaWidth;
        auto *dest = reinterpret_cast<unsigned char *>(s->DestPtr);
        s->DestPtr = reinterpret_cast<unsigned short *>(dest + (s->SpanWidth * 2 + s->SurfacePitch));
    }
}
} // extern "C"
