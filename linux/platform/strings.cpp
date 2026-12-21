// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#define RA2_WIDE_IMPLEMENTATION
#include "ra2_wide.h"
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <string_view>

void _makepath(char* path, const char* drive, const char* dir, const char* name, const char* ext)
{
    if (!path) return;
    if (drive && *drive) {
        *path++ = *drive;
        *path++ = ':';
    }
    auto append = [&](const char* part) {
        if (part) {
            const auto n = std::strlen(part);
            std::memmove(path, part, n);
            path += n;
        }
    };
    if (dir && *dir) {
        append(dir);
        if (path[-1] != '/' && path[-1] != '\\') *path++ = '\\';
    }
    append(name);
    if (ext && *ext) {
        if (*ext != '.') *path++ = '.';
        append(ext);
    }
    *path = 0;
}

void _splitpath(const char* path, char* drive, char* dir, char* name, char* ext)
{
    using View = std::string_view;
    const View text(path ? path : "");
    const size_t base = text.size() > 1 && text[1] == ':' ? 2 : 0;
    const View rest = text.substr(base);
    const size_t first = rest.find_last_of("/\\") + 1;
    const View filename = rest.substr(first);
    const size_t dot = filename.find_last_of('.');
    auto copy = [](char* out, View part) {
        if (out) {
            if (!part.empty()) std::memmove(out, part.data(), part.size());
            out[part.size()] = 0;
        }
    };
    copy(drive, text.substr(0, base));
    copy(dir, rest.substr(0, first));
    copy(name, filename.substr(0, dot));
    copy(ext, dot == View::npos ? View{} : filename.substr(dot));
}

extern "C" unsigned int _mbsnccnt(const unsigned char* str, unsigned int count)
{
    unsigned n = 0;
    if (str) {
        for (unsigned i = 0; i < count && str[i]; ++i) {
            unsigned size = str[i] < 0x80 ? 1 : str[i] < 0xe0 ? 2 : str[i] < 0xf0 ? 3 : 4;
            if (size > count - i) break;
            // Stop at the same malformed input as MultiByteToWideChar.
            if (size > 1 && !ra2_mb_to_wide(reinterpret_cast<const char*>(str + i), size, nullptr, 0))
                break;
            i += size - 1;
            ++n;
        }
    }
    return n;
}

static int converted(int result)
{
    if (!result)
        SetLastError(errno == ERANGE ? ERROR_INSUFFICIENT_BUFFER :
                     errno == EILSEQ ? ERROR_NO_UNICODE_TRANSLATION : ERROR_INVALID_PARAMETER);
    return result;
}

int WINAPI MultiByteToWideChar(UINT page, DWORD, const char* text, int n, WCHAR* dest, int capacity)
{
    if (page != CP_ACP && page != CP_OEMCP && page != CP_UTF8) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return converted(ra2_mb_to_wide(text, n, dest, capacity));
}

int WINAPI WideCharToMultiByte(UINT page, DWORD, const WCHAR* text, int n,
                               char* dest, int capacity, const char*, BOOL* substituted)
{
    if (page != CP_ACP && page != CP_OEMCP && page != CP_UTF8) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (substituted) *substituted = FALSE;
    return converted(ra2_wide_to_mb(text, n, dest, capacity));
}

BOOL WINAPI CharToOemBuffA(LPCSTR from, LPSTR to, DWORD len)
{
    if (!from || !to) return FALSE;
    std::memmove(to, from, len);
    return TRUE;
}

int WINAPI lstrlenA(LPCSTR text) { return text ? std::strlen(text) : 0; }
LPSTR WINAPI lstrcatA(LPSTR to, LPCSTR from) { return std::strcat(to, from); }
LPSTR WINAPI lstrcpyA(LPSTR to, LPCSTR from) { return std::strcpy(to, from); }

int WINAPIV wsprintfA(char* dest, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    const int size = std::vsnprintf(dest, 1024, fmt, args);
    va_end(args);
    return size >= 1024 ? 1024 : size;
}

int WINAPI MulDiv(int a, int b, int c)
{
    if (!c) return -1;
    long long p = static_cast<long long>(a) * b;
    long long q = c;
    if (q < 0) { q = -q; p = -p; }
    p = (p + (p < 0 ? -q : q) / 2) / q;
    return p < INT_MIN || p > INT_MAX ? -1 : static_cast<int>(p);
}
