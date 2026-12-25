// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_wide.h"
#include "upper.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#include <string>

namespace
{
// These locale functions take scalar wint_t values, never a pointer to the
// game's 16-bit text. Do not change the process's numeric or text locale.
locale_t text_locale()
{
#ifdef __APPLE__
    static locale_t locale = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", nullptr);
#else
    static locale_t locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", nullptr);
#endif
    return locale;
}

int fold(wchar_t c)
{
    const int upper = ra2::unicode::upper(c);
    return upper >= 'A' && upper <= 'Z' ? upper + 32 : upper;
}

long long number(const wchar_t *text, wchar_t **end, int base)
{
    if (end)
        *end = const_cast<wchar_t *>(text);
    if (base != 0 && (base < 2 || base > 36)) {
        errno = EINVAL;
        return 0;
    }
    std::string ascii;
    for (auto *p = text; *p && *p < 128; ++p)
        ascii += static_cast<char>(*p);
    char *stop;
    long long value = std::strtoll(ascii.c_str(), &stop, base);
    if (end)
        *end += stop - ascii.c_str();
    return value;
}
} // namespace

std::size_t ra2_wcslen(const wchar_t *text)
{
    auto *p = text;
    while (*p)
        ++p;
    return p - text;
}

wchar_t *ra2_wcscpy(wchar_t *out, const wchar_t *text)
{
    std::memmove(out, text, (ra2_wcslen(text) + 1) * sizeof(*text));
    return out;
}

wchar_t *ra2_wcsncpy(wchar_t *out, const wchar_t *text, std::size_t n)
{
    std::size_t len = 0;
    while (len < n && text[len])
        ++len;
    std::memmove(out, text, len * sizeof(*text));
    std::fill(out + len, out + n, 0);
    return out;
}

wchar_t *ra2_wcscat(wchar_t *out, const wchar_t *text)
{
    ra2_wcscpy(out + ra2_wcslen(out), text);
    return out;
}

wchar_t *ra2_wcsncat(wchar_t *out, const wchar_t *text, std::size_t n)
{
    auto *tail = out + ra2_wcslen(out);
    while (n-- && *text)
        *tail++ = *text++;
    *tail = 0;
    return out;
}

wchar_t *ra2_wcsdup(const wchar_t *text)
{
    auto *copy = static_cast<wchar_t *>(std::malloc((ra2_wcslen(text) + 1) * sizeof(*text)));
    return copy ? ra2_wcscpy(copy, text) : nullptr;
}

int ra2_wcsncmp(const wchar_t *a, const wchar_t *b, std::size_t n)
{
    for (; n; ++a, ++b, --n)
        if (!*a || *a != *b)
            return int(*a) - int(*b);
    return 0;
}

int ra2_wcscmp(const wchar_t *a, const wchar_t *b) { return ra2_wcsncmp(a, b, SIZE_MAX); }

int ra2_wcsnicmp(const wchar_t *a, const wchar_t *b, std::size_t n)
{
    for (; n; ++a, ++b, --n) {
        int difference = fold(*a) - fold(*b);
        if (!*a || difference)
            return difference;
    }
    return 0;
}

int ra2_wcsicmp(const wchar_t *a, const wchar_t *b) { return ra2_wcsnicmp(a, b, SIZE_MAX); }

wchar_t *ra2_wcsupr(wchar_t *text)
{
    for (auto *p = text; *p; ++p) {
        auto upper = ra2::unicode::upper(*p);
        if (upper <= UINT16_MAX)
            *p = static_cast<wchar_t>(upper);
    }
    return text;
}

int ra2_iswgraph(unsigned c)
{
    if (c >= 0xd800 && c <= 0xdfff)
        return 0;
    if (text_locale())
        return iswgraph_l(c, text_locale());
    return c > 32 && c != 127 && c <= UINT16_MAX;
}

wchar_t *ra2_wcschr(const wchar_t *s, wchar_t c)
{
    while (*s && *s != c)
        ++s;
    return *s == c ? const_cast<wchar_t *>(s) : nullptr;
}

wchar_t *ra2_wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *result = nullptr;
    do {
        if (*s == c)
            result = s;
    } while (*s++);
    return const_cast<wchar_t *>(result);
}

wchar_t *ra2_wcsstr(const wchar_t *s, const wchar_t *needle)
{
    auto n = ra2_wcslen(needle);
    if (!n)
        return const_cast<wchar_t *>(s);
    for (; *s; ++s)
        if (ra2_wcsncmp(s, needle, n) == 0)
            return const_cast<wchar_t *>(s);
    return nullptr;
}

std::size_t ra2_wcscspn(const wchar_t *s, const wchar_t *set)
{
    auto *p = s;
    while (*p && !ra2_wcschr(set, *p))
        ++p;
    return p - s;
}

wchar_t *ra2_wcspbrk(const wchar_t *s, const wchar_t *set)
{
    s += ra2_wcscspn(s, set);
    return *s ? const_cast<wchar_t *>(s) : nullptr;
}

wchar_t *ra2_wcstok(wchar_t *s, const wchar_t *delims)
{
    static thread_local wchar_t *next;
    if (!s)
        s = next;
    next = nullptr;
    if (!s)
        return nullptr;
    while (*s && ra2_wcschr(delims, *s))
        ++s;
    if (!*s)
        return nullptr;
    auto *end = s + ra2_wcscspn(s, delims);
    if (*end) {
        *end = 0;
        next = end + 1;
    }
    return s;
}

long ra2_wcstol(const wchar_t *text, wchar_t **end, int base)
{
    auto value = number(text, end, base);
    if (value < INT32_MIN || value > INT32_MAX) {
        errno = ERANGE;
        return value < 0 ? INT32_MIN : INT32_MAX;
    }
    return static_cast<long>(value);
}

unsigned long ra2_wcstoul(const wchar_t *text, wchar_t **end, int base)
{
    auto value = number(text, end, base);
    if (value > UINT32_MAX || value < -static_cast<long long>(UINT32_MAX)) {
        errno = ERANGE;
        return UINT32_MAX;
    }
    return static_cast<std::uint32_t>(value);
}

wchar_t *ra2_itow(int value, wchar_t *dest, int radix)
{
    if (radix < 2 || radix > 36) {
        *dest = 0;
        errno = EINVAL;
        return dest;
    }
    auto *first = dest;
    unsigned magnitude = value;
    if (value < 0 && radix == 10) {
        *first++ = '-';
        magnitude = 0u - magnitude;
    }
    auto *p = first;
    do {
        *p++ = L"0123456789abcdefghijklmnopqrstuvwxyz"[magnitude % radix];
        magnitude /= radix;
    } while (magnitude);
    *p = 0;
    std::reverse(first, p);
    return dest;
}

// The serial settings dialog only scans the decimal baud rate.
int ra2_swscanf(const wchar_t *text, const wchar_t *format, int *out)
{
    if (ra2_wcscmp(format, L"%d") != 0 || !out) {
        errno = EINVAL;
        return -1;
    }
    while (*text == ' ' || (*text >= '\t' && *text <= '\r'))
        ++text;
    if (!*text)
        return -1;
    wchar_t *end;
    auto value = ra2_wcstol(text, &end, 10);
    if (end == text)
        return 0;
    *out = static_cast<int>(value);
    return 1;
}
