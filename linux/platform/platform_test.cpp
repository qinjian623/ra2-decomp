// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <objbase.h>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

extern "C" unsigned _mbsnccnt(const unsigned char*, unsigned);
void _makepath(char*, const char*, const char*, const char*, const char*);
void _splitpath(const char*, char*, char*, char*, char*);

#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #test); \
    return false; \
} } while (false)

static bool dates()
{
    // Use explicit DST rules so the result is independent of local zoneinfo.
    CHECK(!setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1));
    tzset();
    FILETIME first{}, ft{}, local{};
    SYSTEMTIME st{};
    CHECK(FileTimeToSystemTime(&first, &st));
    CHECK(st.wYear == 1601 && st.wMonth == 1 && st.wDay == 1 && st.wDayOfWeek == 1);
    CHECK(!FileTimeToLocalFileTime(&first, &local)); // Before 1601 in the test time zone.
    st = {1969, 12, 0, 31, 23, 59, 59, 999};
    CHECK(SystemTimeToFileTime(&st, &ft));
    CHECK(((uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) == 116444735999990000ULL);
    CHECK(CompareFileTime(&first, &ft) == -1 && CompareFileTime(&ft, &first) == 1);
    WORD date{}, time{};
    CHECK(!FileTimeToDosDateTime(&ft, &date, &time));

    // Save timestamps after the 32-bit time_t limit, in both winter and summer.
    st = {2040, 2, 0, 29, 4, 30, 12, 345};
    CHECK(SystemTimeToFileTime(&st, &ft) && FileTimeToLocalFileTime(&ft, &local));
    SYSTEMTIME stamp{};
    CHECK(FileTimeToSystemTime(&local, &stamp));
    CHECK(stamp.wDay == 28 && stamp.wHour == 23 && stamp.wMilliseconds == 345);
    char buf[12]{};
    CHECK(GetDateFormatA(LANG_USER_DEFAULT, 0, &stamp, nullptr, nullptr, 0) == 11);
    CHECK(!GetDateFormatA(LANG_USER_DEFAULT, 0, &stamp, nullptr, buf, 10));
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER && !*buf);
    CHECK(GetDateFormatA(LANG_USER_DEFAULT, 0, &stamp, nullptr, buf, sizeof(buf)) == 11);
    CHECK(!std::strcmp(buf, "2040-02-28"));
    CHECK(GetTimeFormatA(LANG_USER_DEFAULT, 0, &stamp, nullptr, buf, sizeof(buf)) == 9);
    CHECK(!std::strcmp(buf, "23:30:12"));

    st.wMonth = 6;
    st.wMilliseconds = 0;
    CHECK(SystemTimeToFileTime(&st, &ft) && FileTimeToLocalFileTime(&ft, &local));
    CHECK(FileTimeToSystemTime(&local, &stamp) && stamp.wDay == 29 && !stamp.wHour);
    CHECK(FileTimeToDosDateTime(&ft, &date, &time));
    CHECK(date == ((60 << 9) | (6 << 5) | 29) && time == ((4 << 11) | (30 << 5) | 6));
    CHECK(DosDateTimeToFileTime(date, time, &local) && !CompareFileTime(&ft, &local));
    CHECK(!DosDateTimeToFileTime(0, 0, &local) && GetLastError() == ERROR_INVALID_PARAMETER);
    st = {2100, 2, 0, 29, 0, 0, 0, 0};
    CHECK(!SystemTimeToFileTime(&st, &ft));
    CHECK(!GetDateFormatA(LANG_USER_DEFAULT, 0, &st, nullptr, buf, sizeof(buf)));
    CHECK(GetTimeFormatA(LANG_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, buf, sizeof(buf)) == 6);
    CHECK(!std::strcmp(buf, "00:00"));
    st.wDay = 28;
    st.wHour = 24;
    CHECK(!GetTimeFormatA(LANG_USER_DEFAULT, 0, &st, nullptr, buf, sizeof(buf)));
    CHECK(GetDateFormatA(LANG_USER_DEFAULT, 0, &st, nullptr, buf, sizeof(buf)) == 11);
    CHECK(CoFileTimeNow(&ft) == S_OK && CoFileTimeNow(nullptr) == E_POINTER);
    return true;
}

static bool strings()
{
    constexpr char name[] = "A地图";
    WCHAR wide[4]{};
    char buf[48]{};
    CHECK(MultiByteToWideChar(CP_ACP, MB_PRECOMPOSED, name, -1, nullptr, 0) == 4);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, 4) == 4);
    CHECK(wide[1] == L'地' && wide[2] == L'图' && !wide[3]);
    CHECK(!WideCharToMultiByte(CP_ACP, 0, wide, -1, buf, 7, nullptr, nullptr));
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER && !*buf);
    CHECK(WideCharToMultiByte(CP_ACP, 0, wide, -1, buf, sizeof(buf), nullptr, nullptr) == 8);
    CHECK(!std::strcmp(buf, name));
    auto bytes = reinterpret_cast<const unsigned char*>(name);
    CHECK(_mbsnccnt(bytes, 3) == 1 && _mbsnccnt(bytes, 4) == 2 && _mbsnccnt(bytes, 8) == 3);
    CHECK(!MultiByteToWideChar(CP_UTF8, 0, "X\xc0\x80", -1, wide, 4));
    CHECK(GetLastError() == ERROR_NO_UNICODE_TRANSLATION);
    CHECK(_mbsnccnt(reinterpret_cast<const unsigned char*>("X\xc0\x80"), 3) == 1);

    char file[24], ext[12];
    _splitpath("D:\\game/maps/test.1.yrm", nullptr, nullptr, file, ext);
    CHECK(!std::strcmp(file, "test.1") && !std::strcmp(ext, ".yrm"));
    _makepath(buf, "D", "\\maps", file, "yrm");
    CHECK(!std::strcmp(buf, "D:\\maps\\test.1.yrm"));
    CHECK(MulDiv(8, 96, 72) == 11 && MulDiv(-3, 1, 2) == -2);
    CHECK(MulDiv(INT_MAX, INT_MAX, INT_MAX) == INT_MAX && MulDiv(INT_MAX, 2, 1) == -1);
    return true;
}

static bool memory()
{
    MEMORYSTATUS status{};
    GlobalMemoryStatus(&status);
    CHECK(status.dwLength == sizeof(status) && status.dwTotalPhys && status.dwMemoryLoad <= 100);
    CHECK(status.dwAvailPhys <= status.dwTotalPhys);
    MEMORY_BASIC_INFORMATION region{};
    CHECK(VirtualQuery(&status, &region, sizeof(region)) == sizeof(region));
    auto base = reinterpret_cast<uintptr_t>(region.BaseAddress);
    auto address = reinterpret_cast<uintptr_t>(&status);
    CHECK(base <= address && address - base < region.RegionSize);
    CHECK(region.State == MEM_COMMIT && region.Protect == PAGE_READWRITE);
    CHECK(!VirtualQuery(nullptr, &region, sizeof(region)) && GetLastError() == ERROR_INVALID_ADDRESS);
    return true;
}

int main()
{
    const bool time_ok = dates();
    return strings() && memory() && time_ok ? 0 : 1;
}
