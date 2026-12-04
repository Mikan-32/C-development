#include "alarm_schedule.h"

#include <stddef.h>

/* 期限までの残り時間をUTCの現在時刻に足し、Androidへ渡せる日時に変換する。 */
bool nk_alarm_schedule_time(int64_t utc_now_ms, int64_t elapsed_now_ms, int64_t deadline_ms,
                            int64_t *out_utc_ms) {
    if (out_utc_ms == NULL || utc_now_ms < 0 || elapsed_now_ms < 0 || deadline_ms <= elapsed_now_ms)
        return false;

    int64_t remaining_ms = deadline_ms - elapsed_now_ms;
    if (utc_now_ms > INT64_MAX - remaining_ms)
        return false;

    *out_utc_ms = utc_now_ms + remaining_ms;
    return true;
}
