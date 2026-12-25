// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cwchar>
#include <cctype>
#include <strings.h>
#ifdef __APPLE__
// Darwin's fd_set must be declared before the Wine socket macros.
#include <unistd.h>
#include <utility>
#endif

#define _CONTROL 0x20
inline int stricmp(const char* a, const char* b) { return strcasecmp(a,b); }
inline int strnicmp(const char* a, const char* b, size_t n) { return strncasecmp(a,b,n); }
inline char* strupr(char* s) {
    for (char* p=s; *p; ++p) *p=std::toupper((unsigned char)*p);
    return s;
}
inline char* strlwr(char* s) {
    for (char* p=s; *p; ++p) *p=std::tolower((unsigned char)*p);
    return s;
}
inline char* itoa(int value, char* dest, int radix) {
    if (radix < 2 || radix > 36) { *dest=0; return dest; }
    char* start=dest;
    unsigned n=value;
    if (value<0 && radix==10) { *start++='-'; n=0u-n; }
    char* p=start;
    do { *p++="0123456789abcdefghijklmnopqrstuvwxyz"[n%radix]; n/=radix; } while(n);
    *p=0;
    while (start < --p) {
        char c=*p; *p=*start; *start++=c;
    }
    return dest;
}

#define _MAX_PATH 260
#define _MAX_DRIVE 3
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256
void _makepath(char* path, const char* drive, const char* dir, const char* name, const char* ext);
void _splitpath(const char* path, char* drive, char* dir, char* name, char* ext);
// On Linux all game functions use the compiler's regular calling convention.
// The VC6 build sets /Gr for declarations without an explicit __fastcall.
#include <minwindef.h>
// Wine masks __declspec by default. Let Clang lower the game's property
// declarations to getters instead of allocating uninitialized data members.
#undef __declspec
#undef __fastcall
#define __fastcall
#define __forceinline inline
#define _asm __asm
#define _itoa itoa
#define _unlink unlink
#define _strdup strdup
#define _strnicmp strnicmp
#define _strlwr strlwr
#define _snprintf snprintf
#define _vsnprintf vsnprintf
inline char* strrev(char* s) {
    for (size_t i=0, n=strlen(s); i<n/2; ++i) {
        char c=s[i]; s[i]=s[n-1-i]; s[n-1-i]=c;
    }
    return s;
}

#include <cfenv>
#define _RC_CHOP 0x300
#define MCW_RC 0x300
inline unsigned _controlfp(unsigned value, unsigned mask) {
    if ((mask & MCW_RC) == MCW_RC) {
        static const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
        std::fesetround(modes[(value & MCW_RC) >> 8]);
    }
    switch(std::fegetround()) {
        case FE_DOWNWARD: return 0x100;
        case FE_UPWARD: return 0x200;
        case FE_TOWARDZERO: return _RC_CHOP;
        default: return 0;
    }
}

template <class T, class U> inline T ra2_copy_bits(const U& source) {
    static_assert(sizeof(T) == sizeof(U));
    T value;
    std::memcpy(&value, &source, sizeof(T));
    return value;
}

#include "ra2_wide.h"
