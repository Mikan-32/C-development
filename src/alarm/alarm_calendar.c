#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "alarm_calendar.h"

#include <stddef.h>
#include <time.h>

// WindowsとAndroidで、それぞれ結果を呼び出し側へ格納する日時変換を使う。
static bool read_local_time(time_t instant, struct tm *out_local) {
#if defined(_WIN32)
    // Windowsの日時APIの上限である3000年末を超える値は、先に拒否する。
    if ((uint64_t)instant > UINT64_C(32535215999))
        return false;

    return localtime_s(out_local, &instant) == 0;
#else
    return localtime_r(&instant, out_local) != NULL;
#endif
}

// 日付の繰り上がりと夏時間を考慮して、指定した日の時刻を変換する。
static bool convert_day(const struct tm *today, int days, int hour, int minute, int64_t *out_ms) {
    struct tm candidate = *today;

    candidate.tm_mday += days;
    candidate.tm_hour = hour;
    candidate.tm_min = minute;
    candidate.tm_sec = 0;
    candidate.tm_isdst = -1;

    time_t instant = mktime(&candidate);

    if (instant < 0 || (uint64_t)instant > (uint64_t)(INT64_MAX / 1000))
        return false;

    *out_ms = (int64_t)instant * INT64_C(1000);
    return true;
}

// 同じ現在日時を基準に、平日用と休日用の候補をまとめて作る。
bool nk_alarm_calendar_make(const nk_alarm_settings *settings, int64_t utc_now_ms,
                            nk_alarm_calendar *out_calendar) {
    if (!nk_alarm_settings_valid(settings) || utc_now_ms < 0 || out_calendar == NULL)
        return false;

    time_t instant = (time_t)(utc_now_ms / 1000);
    struct tm today;

    if ((int64_t)instant != utc_now_ms / 1000 || !read_local_time(instant, &today))
        return false;

    nk_alarm_calendar calendar = {.utc_now_ms = utc_now_ms, .weekday = today.tm_wday};

    for (int day = 0; day < 7; ++day) {
        if (!convert_day(&today, day, settings->weekday.hour, settings->weekday.minute,
                         &calendar.weekday_ms[day]) ||
            !convert_day(&today, day, settings->weekend.hour, settings->weekend.minute,
                         &calendar.weekend_ms[day]))
            return false;
    }

    *out_calendar = calendar;
    return true;
}
