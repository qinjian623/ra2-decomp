// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdlib>
#include <cwchar>
#include <cwctype>

static_assert(sizeof(wchar_t) == 2, "Game text requires -fshort-wchar");

// All lengths count UTF-16 units or UTF-8 bytes. For Win32 conversion callers,
// -1 includes the terminator, positive input lengths preserve embedded NULs,
// and zero output capacity queries the required length without writing.
extern "C" {
int ra2_mb_to_wide(const char *, int, wchar_t *, int);
int ra2_wide_to_mb(const wchar_t *, int, char *, int);
std::size_t ra2_mbstowcs(wchar_t *, const char *, std::size_t);
std::size_t ra2_wcstombs(char *, const wchar_t *, std::size_t);
int ra2_putws(const wchar_t *);

std::size_t ra2_wcslen(const wchar_t *);
wchar_t *ra2_wcscpy(wchar_t *, const wchar_t *);
wchar_t *ra2_wcsncpy(wchar_t *, const wchar_t *, std::size_t);
wchar_t *ra2_wcscat(wchar_t *, const wchar_t *);
wchar_t *ra2_wcsncat(wchar_t *, const wchar_t *, std::size_t);
wchar_t *ra2_wcsdup(const wchar_t *);
int ra2_wcscmp(const wchar_t *, const wchar_t *);
int ra2_wcsncmp(const wchar_t *, const wchar_t *, std::size_t);
int ra2_wcsicmp(const wchar_t *, const wchar_t *);
int ra2_wcsnicmp(const wchar_t *, const wchar_t *, std::size_t);
wchar_t *ra2_wcsupr(wchar_t *);
int ra2_iswgraph(unsigned);
wchar_t *ra2_wcschr(const wchar_t *, wchar_t);
wchar_t *ra2_wcsrchr(const wchar_t *, wchar_t);
wchar_t *ra2_wcsstr(const wchar_t *, const wchar_t *);
wchar_t *ra2_wcspbrk(const wchar_t *, const wchar_t *);
std::size_t ra2_wcscspn(const wchar_t *, const wchar_t *);
wchar_t *ra2_wcstok(wchar_t *, const wchar_t *);
long ra2_wcstol(const wchar_t *, wchar_t **, int);
unsigned long ra2_wcstoul(const wchar_t *, wchar_t **, int);
wchar_t *ra2_itow(int, wchar_t *, int);

int ra2_swscanf(const wchar_t *, const wchar_t *, int *);
int ra2_swprintf(wchar_t *, std::size_t, const wchar_t *, ...);
int ra2_vswprintf(wchar_t *, std::size_t, const wchar_t *, std::va_list);
}

#ifndef RA2_WIDE_IMPLEMENTATION
// Keep the libc symbol table and the host's 32-bit wchar_t functions intact.
// The game uses VC6's two-argument wcstok and unsized wide printf signatures.
#define wcslen ra2_wcslen
#define wcscpy ra2_wcscpy
#define wcsncpy ra2_wcsncpy
#define wcscat ra2_wcscat
#define wcsncat ra2_wcsncat
#define wcsdup ra2_wcsdup
#define _wcsdup ra2_wcsdup
#define wcscmp ra2_wcscmp
#define wcsncmp ra2_wcsncmp
#define wcsicmp ra2_wcsicmp
#define wcsnicmp ra2_wcsnicmp
#define wcsupr ra2_wcsupr
#ifndef _wcsicmp
#define _wcsicmp wcsicmp
#endif
#ifndef _wcsnicmp
#define _wcsnicmp wcsnicmp
#endif
#ifndef _wcsupr
#define _wcsupr wcsupr
#endif
#define iswgraph ra2_iswgraph
#define wcschr ra2_wcschr
#define wcsrchr ra2_wcsrchr
#define wcsstr ra2_wcsstr
#define wcspbrk ra2_wcspbrk
#define wcscspn ra2_wcscspn
#define wcstok ra2_wcstok
#define wcstol(...) ra2_wcstol(__VA_ARGS__)
#define wcstoul(...) ra2_wcstoul(__VA_ARGS__)
#define _itow ra2_itow
#define _putws ra2_putws
#define mbstowcs(...) ra2_mbstowcs(__VA_ARGS__)
#define wcstombs(...) ra2_wcstombs(__VA_ARGS__)
#define swscanf ra2_swscanf
#define RA2_WIDE_CAPACITY(out) (__builtin_object_size((out), 1) / sizeof(wchar_t))
#define swprintf(out, ...) ra2_swprintf((out), RA2_WIDE_CAPACITY(out), __VA_ARGS__)
#define vswprintf(out, ...) ra2_vswprintf((out), RA2_WIDE_CAPACITY(out), __VA_ARGS__)
#endif
