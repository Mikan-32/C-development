#include "alarm_next.h"

#include <stddef.h>

/* 今日から順に設定を調べ、現在より後になる最初のアラーム候補を返す。 */
bool nk_alarm_next_find(const nk_alarm_settings *settings, int today_weekday, int64_t utc_now_ms,
                        nk_alarm_time_resolver resolve, void *context, nk_alarm_next *out_next) {
    if (!nk_alarm_settings_valid(settings) || today_weekday < 0 || today_weekday > 6 ||
        utc_now_ms < 0 || resolve == NULL || out_next == NULL)
        return false;

    nk_alarm_next next = {0};
    if (!settings->weekday.enabled && !settings->weekend.enabled) {
        *out_next = next;
        return true;
    }

    for (int days = 0; days < 7; ++days) {
        int weekday = (today_weekday + days) % 7;
        const nk_alarm_day_setting *day =
            weekday == 0 || weekday == 6 ? &settings->weekend : &settings->weekday;
        if (!day->enabled)
            continue;

        int64_t candidate_ms = -1;
        if (!resolve(context, days, day->hour, day->minute, &candidate_ms) || candidate_ms < 0)
            return false;
        if (candidate_ms <= utc_now_ms)
            continue;

        next = (nk_alarm_next){.enabled = true,
                               .days_ahead = days,
                               .weekday = weekday,
                               .hour = day->hour,
                               .minute = day->minute,
                               .at_utc_ms = candidate_ms};
        *out_next = next;
        return true;
    }

    return false;
}
