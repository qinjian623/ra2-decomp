// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_wide.h"
#include "utf16.h"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace
{
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) +             \
                                     ": " #expr);                                                  \
    } while (false)

void strings()
{
    wchar_t buf[32] = L"xxxxxx";
    CHECK(wcslen(L"A中\U0001f642") == 4);
    CHECK(wcsncpy(buf, L"abc", 5) == buf && buf[4] == 0 && buf[5] == 'x');
    CHECK(wcsncmp(buf, L"abcd", 3) == 0 && wcscmp(buf, L"abcd") < 0);
    CHECK(wcsncpy(buf, L"XYZA", 2) == buf && wcscmp(buf, L"XYc") == 0);
    CHECK(wcscat(buf, L"区") == buf && wcsncat(buf, L"123", 1) == buf);
    CHECK(wcscmp(buf, L"XYc区1") == 0);
    CHECK(wcsicmp(buf, L"xyC区1") == 0 && _wcsicmp(buf, L"xyz") < 0);
    CHECK(wcsnicmp(buf, L"xYC区2", 4) == 0 && _wcsnicmp(buf, L"xY", 3) > 0);
    CHECK(_wcsupr(buf) == buf && wcscmp(buf, L"XYC区1") == 0);
    CHECK(wcsupr(buf) == buf && !iswgraph(' ') && iswgraph('x') && iswgraph(L'界'));
    auto *copy = _wcsdup(buf);
    CHECK(copy != buf && wcscmp(copy, buf) == 0);
    std::free(copy);

    CHECK(wcsicmp(L"Été.КАРТЫ", L"ÉTÉ.карты") == 0);
    CHECK(wcsnicmp(L"éΣς", L"Éσσ", 3) == 0);
    wcscpy(buf, L"Été.карты.ß");
    CHECK(_wcsupr(buf) == buf && !wcscmp(buf, L"ÉTÉ.КАРТЫ.ß"));

    CHECK(wcscpy(buf, L"ab:xx:yz") == buf);
    CHECK(wcschr(buf, L':') == buf + 2 && wcsrchr(buf, L':') == buf + 5);
    CHECK(!wcschr(buf, L'!') && !wcsrchr(buf, L'!'));
    CHECK(wcschr(buf, 0) == buf + 8 && wcsrchr(buf, 0) == buf + 8);
    CHECK(wcsstr(buf, L"") == buf && wcsstr(buf, L"xx") == buf + 3);
    CHECK(!wcsstr(buf, L"yzz") && !wcspbrk(buf, L"012"));
    CHECK(wcspbrk(buf, L"123:") == buf + 2 && wcscspn(buf, L"y") == 6);

    wcscpy(buf, L" ,a, b,,");
    CHECK(!wcscmp(wcstok(buf, L" ,"), L"a"));
    CHECK(!wcscmp(wcstok(nullptr, L" ,"), L"b"));
    CHECK(!wcstok(nullptr, L" ,") && !wcstok(nullptr, L" ,"));
}

void numbers()
{
    wchar_t *end;
    CHECK(wcstol(L" -42pt", &end, 10) == -42 && *end == 'p');
    CHECK(wcstoul(L"0xFF中", &end, 0) == 255 && *end == L'中');
    CHECK(wcstoul(L"-1", nullptr, 10) == UINT32_MAX);
    errno = 0;
    CHECK(wcstol(L"-2147483649", nullptr, 10) == INT32_MIN && errno == ERANGE);
    errno = 0;
    CHECK(wcstoul(L"4294967296", nullptr, 10) == UINT32_MAX && errno == ERANGE);
    wchar_t buf[40];
    CHECK(_itow(INT_MIN, buf, 10) == buf && wcscmp(buf, L"-2147483648") == 0);
    CHECK(!wcscmp(_itow(-1, buf, 16), L"ffffffff"));
    CHECK(!wcscmp(_itow(35, buf, 36), L"z"));
    CHECK(!wcscmp(_itow(0, buf, 2), L"0"));
    int baud = 0;
    CHECK(swscanf(L" 9600", L"%d", &baud) == 1 && baud == 9600);
    CHECK(swscanf(L"??", L"%d", &baud) == 0 && baud == 9600);
    CHECK(swscanf(L"", L"%d", &baud) == -1);
}

void conversion()
{
    constexpr char utf8[] = "A中\U0001f642";
    constexpr wchar_t text[] = L"A中\U0001f642";
    wchar_t wide[8] = L"xxxxxxx";
    char mb[10] = "zzzzzzzzz";
    CHECK(mbstowcs(nullptr, utf8, 0) == 4);
    CHECK(wcstombs(nullptr, text, 0) == 8);
    CHECK(mbstowcs(wide, utf8, 3) == 2 && wide[2] == L'x'); // no lone high surrogate
    CHECK(wcstombs(mb, text, 7) == 4 && mb[4] == 'z');
    CHECK(ra2_mb_to_wide(utf8, -1, nullptr, 0) == 5);
    CHECK(ra2_wide_to_mb(text, -1, nullptr, 0) == 9);
    CHECK(!ra2_mb_to_wide(utf8, -1, wide, 4) && errno == ERANGE && wide[2] == L'x');
    CHECK(!ra2_wide_to_mb(text, -1, mb, 8) && errno == ERANGE && mb[4] == 'z');
    CHECK(ra2_mb_to_wide(utf8, -1, wide, 5) == 5 && !wcscmp(wide, text));
    CHECK(ra2_wide_to_mb(text, -1, mb, 9) == 9 && !std::strcmp(mb, utf8));
    CHECK(ra2_mb_to_wide("a\0b", 3, wide, 3) == 3 && wide[1] == 0 && wide[2] == 'b');
    CHECK(ra2_wide_to_mb(L"a\0b", 3, mb, 3) == 3 && mb[1] == 0 && mb[2] == 'b');
    CHECK(!ra2_mb_to_wide("", 0, wide, 8) && errno == EINVAL);
    CHECK(!ra2_wide_to_mb(nullptr, -1, mb, 0) && errno == EINVAL);
    for (const char *s : {"\xc0\x80", "\xff", "\xed\xa0\x80", "\xe4\xb8", "\xf4\x90\x80\x80",
                          "\xf0\x80\x80\x80", "\xe0\x80\x80"}) {
        CHECK(!ra2_mb_to_wide(s, -1, wide, 8) && errno == EILSEQ);
        CHECK(mbstowcs(wide, s, 8) == SIZE_MAX && errno == EILSEQ);
    }
    const wchar_t malformed[] = {0xd800, L'a', 0xdc00, 0};
    std::uint32_t point = 0;
    CHECK(!ra2::unicode::decode(malformed, 2, point));
    CHECK(!ra2::unicode::decode(malformed + 2, 1, point));
    CHECK(!ra2::unicode::decode(L"𠀀", 1, point));
    CHECK(ra2::unicode::decode(L"𠀀", 2, point) == 2 && point == 0x20000);
    CHECK(ra2::unicode::prefix_length(L"桥𠀀北", 2) == 1);
    CHECK(ra2::unicode::prefix_length(L"桥𠀀北", 3) == 3);
    CHECK(ra2::unicode::prefix_length(L"桥𠀀北", 20) == 4);
    CHECK(!ra2::unicode::encode(0xd800, wide) && !ra2::unicode::encode(0x110000, wide));
    CHECK(ra2::unicode::encode(0x10ffff, wide) == 2 && wide[0] == 0xdbff && wide[1] == 0xdfff);
    CHECK(!ra2_wide_to_mb(malformed, 1, mb, 10) && errno == EILSEQ);
    CHECK(wcstombs(mb, malformed, 10) == SIZE_MAX && errno == EILSEQ);
    CHECK(wcstombs(mb, malformed + 2, 10) == SIZE_MAX && errno == EILSEQ);
    CHECK(_putws(L"UTF-16 文字") >= 0);
}

int variadic(wchar_t *out, const wchar_t *format, ...)
{
    std::va_list args;
    va_start(args, format);
    int result = vswprintf(out, format, args);
    va_end(args);
    return result;
}

void formatting()
{
    wchar_t out[256];
    CHECK(swprintf(out, L"%s  %d:%02d:%02d", L"回合", 1, 2, 3) == 11);
    CHECK(wcscmp(out, L"回合  1:02:03") == 0);
    CHECK(swprintf(out, L"%02ld:%02ld:%02ld", 3L, 4L, 5L) == 8);
    CHECK(!wcscmp(out, L"03:04:05"));
    CHECK(variadic(out, L"%hs %S %ls", "中文", "ab", L"一") == 7);
    CHECK(!wcscmp(out, L"中文 ab 一"));
    CHECK(swprintf(out, L"%c%d-%d%c", L'(', 4, 8, L')') == 5 && !wcscmp(out, L"(4-8)"));
    CHECK(swprintf(out, L"%%0%dd", 4) == 4 && !wcscmp(out, L"%04d"));
    CHECK(swprintf(out, out, 37) == 4 && !wcscmp(out, L"0037"));
    CHECK(swprintf(out, L"%s:%3d%%", out, 85) == 9 && !wcscmp(out, L"0037: 85%"));
    CHECK(swprintf(out, L"%#x %.2f %+d", 0x3f8u, 0.5, -3) == 13 && !wcscmp(out, L"0x3f8 0.50 -3"));
    CHECK(swprintf(out, L"%*.*s", -4, 2, L"abc") == 4 && !wcscmp(out, L"ab  "));
    CHECK(swprintf(out, L"%I64d", 123456789012LL) == 12 && !wcscmp(out, L"123456789012"));
    CHECK(swprintf(out, L"%100d", 1) == 100 && out[99] == '1');
    CHECK(swprintf(out, L"%n") < 0 && out[0] == 0);
    wchar_t small[3] = L"ok";
    CHECK(swprintf(small, L"%s", L"bad") < 0 && small[0] == 0);
}
} // namespace

int main()
try {
    strings();
    numbers();
    conversion();
    formatting();
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
