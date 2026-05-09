#include "Time.h"

#include <windows.h>

namespace copyp::tm {

uint64_t NowMs() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart  = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    // FILETIME is 100-ns since 1601-01-01. Convert to ms since 1970-01-01.
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    return (u.QuadPart - kEpochDiff100ns) / 10000ULL;
}

std::wstring Relative(uint64_t past_ms, uint64_t now_ms) {
    if (past_ms > now_ms) return L"now";
    uint64_t s = (now_ms - past_ms) / 1000ULL;
    if (s < 30)        return L"now";
    if (s < 3600)      return std::to_wstring(s / 60) + L"m";
    if (s < 86400)     return std::to_wstring(s / 3600) + L"h";
    uint64_t d = s / 86400;
    if (d == 1)        return L"昨天";
    if (d < 7)         return std::to_wstring(d) + L"天前";
    return std::to_wstring(d / 7) + L"周前";
}

namespace {
// ms → local SYSTEMTIME. Returns false if the underlying conversion fails
// (only happens for absurd timestamps far outside FILETIME's range).
bool ToLocal(uint64_t ms, SYSTEMTIME& out) {
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    ULARGE_INTEGER u{};
    u.QuadPart = ms * 10000ULL + kEpochDiff100ns;
    FILETIME ft{ u.LowPart, u.HighPart };
    FILETIME local{};
    if (!FileTimeToLocalFileTime(&ft, &local)) return false;
    return FileTimeToSystemTime(&local, &out) != 0;
}
}

std::wstring DayBucket(uint64_t past_ms, uint64_t now_ms) {
    SYSTEMTIME p{}, n{};
    if (!ToLocal(past_ms, p) || !ToLocal(now_ms, n)) return L"";

    auto days_diff = [](const SYSTEMTIME& a, const SYSTEMTIME& b) -> int {
        // Convert two midnight-aligned local dates to a day count via
        // SystemTimeToFileTime then subtract. 100ns / day = 864e9.
        SYSTEMTIME ma = a, mb = b;
        ma.wHour = ma.wMinute = ma.wSecond = ma.wMilliseconds = 0;
        mb.wHour = mb.wMinute = mb.wSecond = mb.wMilliseconds = 0;
        FILETIME fa{}, fb{};
        SystemTimeToFileTime(&ma, &fa);
        SystemTimeToFileTime(&mb, &fb);
        ULARGE_INTEGER ua{ fa.dwLowDateTime, fa.dwHighDateTime };
        ULARGE_INTEGER ub{ fb.dwLowDateTime, fb.dwHighDateTime };
        int64_t diff = (int64_t)(ub.QuadPart - ua.QuadPart) / 864000000000LL;
        return (int)diff;
    };

    int d = days_diff(p, n);
    if (d <= 0) return L"今天";
    if (d == 1) return L"昨天";
    wchar_t buf[32];
    if (p.wYear == n.wYear) {
        swprintf_s(buf, L"%02u-%02u", p.wMonth, p.wDay);
    } else {
        swprintf_s(buf, L"%04u-%02u-%02u", p.wYear, p.wMonth, p.wDay);
    }
    return buf;
}

}  // namespace copyp::tm
