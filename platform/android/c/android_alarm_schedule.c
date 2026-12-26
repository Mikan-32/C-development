#include "android_alarm_schedule.h"

#include "android_bridge.h"

#include <stddef.h>

typedef struct alarm_calendar {
    const nk_alarm_settings *settings;
    nk_android_alarm_clock clock;
} alarm_calendar;

/* 1度に変換して受け取った候補から、指定された日の時刻を返す。 */
static bool resolve_time(void *context, int days, int hour, int minute, int64_t *out_utc_ms) {
    const alarm_calendar *calendar = context;
    if (days < 0 || days > 6 || out_utc_ms == NULL)
        return false;
    const nk_alarm_day_setting *weekday = &calendar->settings->weekday;
    const nk_alarm_day_setting *weekend = &calendar->settings->weekend;
    if (hour == weekday->hour && minute == weekday->minute)
        *out_utc_ms = calendar->clock.weekday_ms[days];
    else if (hour == weekend->hour && minute == weekend->minute)
        *out_utc_ms = calendar->clock.weekend_ms[days];
    else
        return false;
    return true;
}

/* 設定の保存と切り離して、OS側の予約更新の成否を返す。 */
nk_result nk_android_alarm_apply(const nk_alarm_settings *settings, nk_alarm_next *out_next) {
    if (!nk_alarm_settings_valid(settings) || out_next == NULL)
        return NK_ERROR_ARGUMENT;
    nk_alarm_next next = {0};
    nk_result result;
    if (!settings->weekday.enabled && !settings->weekend.enabled)
        result = nk_android_bridge_alarm_cancel(NK_ANDROID_USER_ALARM_ID);
    else {
        alarm_calendar calendar = {.settings = settings};
        result = nk_android_bridge_alarm_clock(settings, &calendar.clock);
        if (result != NK_OK)
            return result;
        if (!nk_alarm_next_find(settings, calendar.clock.weekday, calendar.clock.utc_now_ms,
                                resolve_time, &calendar, &next))
            return NK_ERROR_IO;
        // 設定回数が1回以上なら、通知のスヌーズ操作を許可する。
        result =
            nk_android_bridge_alarm_schedule(NK_ANDROID_USER_ALARM_ID, next.at_utc_ms,
                                             settings->max_count > 0, "ねむのき", "起きる時刻です");
    }
    if (result == NK_OK)
        *out_next = next;
    return result;
}
