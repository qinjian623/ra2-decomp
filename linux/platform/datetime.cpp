// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <objbase.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {
constexpr int64_t ticks = 10000000;
constexpr int64_t epoch = 11644473600LL;
static_assert(sizeof(time_t) == 8, "FILETIME needs 64-bit time_t");

uint64_t bits(const FILETIME& ft)
{
    return (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

void store(FILETIME& ft, uint64_t t)
{
    ft.dwLowDateTime = DWORD(t);
    ft.dwHighDateTime = DWORD(t >> 32);
}

bool invalid()
{
    SetLastError(ERROR_INVALID_PARAMETER);
    return false;
}

bool encode(const SYSTEMTIME& st, FILETIME& ft)
{
    if (st.wYear < 1601 || st.wYear > 30827 || st.wMilliseconds >= 1000) return invalid();
    std::tm t{};
    t.tm_year = st.wYear - 1900;
    t.tm_mon = st.wMonth - 1;
    t.tm_mday = st.wDay;
    t.tm_hour = st.wHour;
    t.tm_min = st.wMinute;
    t.tm_sec = st.wSecond;
    const auto secs = timegm(&t);
    if (t.tm_year != st.wYear-1900 || t.tm_mon != st.wMonth-1 || t.tm_mday != st.wDay ||
        t.tm_hour != st.wHour || t.tm_min != st.wMinute || t.tm_sec != st.wSecond) return invalid();
    store(ft, (secs + epoch) * ticks + st.wMilliseconds * 10000);
    return true;
}

int format(const SYSTEMTIME* st, char* out, int capacity, DWORD flags, bool date)
{
    SYSTEMTIME now;
    if (!st) {
        FILETIME utc, local;
        if (CoFileTimeNow(&utc) != S_OK || !FileTimeToLocalFileTime(&utc, &local) ||
            !FileTimeToSystemTime(&local, &now)) return 0;
        st = &now;
    } else if (date) {
        // Date and time formatters only consume their own fields.
        FILETIME ignored;
        if (!encode({st->wYear, st->wMonth, 0, st->wDay, 0, 0, 0, 0}, ignored)) return 0;
    } else if (st->wHour >= 24 || st->wMinute >= 60 || st->wSecond >= 60 || st->wMilliseconds >= 1000) {
        return invalid();
    }
    char temp[32];
    int length;
    if (date)
        length = std::snprintf(temp, sizeof(temp), "%04u-%02u-%02u", st->wYear, st->wMonth, st->wDay);
    else
        length = std::snprintf(temp, sizeof(temp), (flags & TIME_NOMINUTESORSECONDS) ? "%02u" :
                               (flags & TIME_NOSECONDS) ? "%02u:%02u" : "%02u:%02u:%02u",
                               st->wHour, st->wMinute, st->wSecond);
    ++length;
    if (capacity == 0) return length;
    if (!out || capacity < length) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    std::memcpy(out, temp, length);
    return length;
}
} // namespace

HRESULT WINAPI CoFileTimeNow(FILETIME* ft)
{
    if (!ft) return E_POINTER;
    timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now)) return E_FAIL;
    store(*ft, (now.tv_sec + epoch) * ticks + now.tv_nsec / 100);
    return S_OK;
}

int WINAPI CompareFileTime(const FILETIME* a, const FILETIME* b)
{
    return (bits(*a) > bits(*b)) - (bits(*a) < bits(*b));
}

BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME* time, FILETIME* ft)
{
    return time && ft ? encode(*time, *ft) : invalid();
}

BOOL WINAPI FileTimeToSystemTime(const FILETIME* ft, SYSTEMTIME* st)
{
    if (!ft || !st || (ft->dwHighDateTime & 0x80000000U)) return invalid();
    const uint64_t raw = bits(*ft);
    const time_t secs = static_cast<time_t>(raw / ticks) - epoch;
    std::tm t{};
    if (!gmtime_r(&secs, &t)) return invalid();
    *st = {WORD(t.tm_year + 1900), WORD(t.tm_mon + 1), WORD(t.tm_wday), WORD(t.tm_mday),
           WORD(t.tm_hour), WORD(t.tm_min), WORD(t.tm_sec), WORD((raw % ticks) / 10000)};
    return TRUE;
}

void WINAPI GetSystemTime(SYSTEMTIME* st)
{
    FILETIME now;
    if (CoFileTimeNow(&now) == S_OK) FileTimeToSystemTime(&now, st);
}

BOOL WINAPI FileTimeToLocalFileTime(const FILETIME* ft, FILETIME* out)
{
    if (!ft || !out || (ft->dwHighDateTime & 0x80000000U)) return invalid();
    const auto raw = bits(*ft);
    const time_t secs = static_cast<time_t>(raw / ticks) - epoch;
    std::tm local{};
    if (!localtime_r(&secs, &local)) return invalid();
    const auto shifted = raw + local.tm_gmtoff * ticks;
    if (shifted > INT64_MAX) return invalid();
    store(*out, shifted);
    return TRUE;
}

BOOL WINAPI DosDateTimeToFileTime(WORD date, WORD time, FILETIME* ft)
{
    SYSTEMTIME st{WORD((date >> 9) + 1980), WORD((date >> 5) & 15), 0, WORD(date & 31),
                  WORD(time >> 11), WORD((time >> 5) & 63), WORD((time & 31) * 2), 0};
    return SystemTimeToFileTime(&st, ft);
}

BOOL WINAPI FileTimeToDosDateTime(const FILETIME* ft, WORD* date, WORD* time)
{
    SYSTEMTIME st;
    if (!date || !time || !FileTimeToSystemTime(ft, &st) || st.wYear < 1980 || st.wYear > 2107)
        return invalid();
    *date = WORD(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
    *time = WORD((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
    return TRUE;
}

int WINAPI GetDateFormatA(LCID, DWORD flags, const SYSTEMTIME* t, const char* pattern, char* out, int n)
{
    if (pattern) return invalid();
    return format(t, out, n, flags, true);
}

int WINAPI GetTimeFormatA(LCID, DWORD flags, const SYSTEMTIME* t, const char* pattern, char* out, int n)
{
    if (pattern) return invalid();
    return format(t, out, n, flags, false);
}
