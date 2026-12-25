// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

struct BinkInfo;
namespace ra2::movie {
// The standalone viewer opens its own SDL stream without a DirectSound device.
bool enable_sound(bool enable);
}

extern "C" {
char* WINAPI BinkGetError();
BinkInfo* WINAPI BinkOpen(const void*, unsigned);
void* WINAPI BinkOpenDirectSound(UINT_PTR);
int WINAPI BinkSetSoundSystem(void*, UINT_PTR);
int WINAPI BinkSetVolume(BinkInfo*, int);
int WINAPI BinkDDSurfaceType(void*);
int WINAPI BinkDoFrame(BinkInfo*);
int WINAPI BinkWait(BinkInfo*);
int WINAPI BinkAtEnd(BinkInfo*);
int WINAPI BinkPause(BinkInfo*, int);
int WINAPI BinkCopyToBuffer(BinkInfo*, void*, int, unsigned, unsigned, unsigned, unsigned);
void WINAPI BinkNextFrame(BinkInfo*);
void WINAPI BinkClose(BinkInfo*);
void WINAPI BinkGoto(BinkInfo*, unsigned, int);
}
