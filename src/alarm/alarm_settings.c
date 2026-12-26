#include "alarm_settings.h"

#include <stddef.h>

/* 設定画面と予約処理で共通に使う初期値を返す。 */
nk_alarm_settings nk_alarm_settings_default(void) {
    return (nk_alarm_settings){.weekday = {.enabled = true, .hour = 6, .minute = 30},
                               .weekend = {.enabled = false, .hour = 6, .minute = 30},
                               .snooze_min = 5,
                               .max_count = 3};
}

/* 1日分の時刻が、0:00から23:59の範囲に入っているか確認する。 */
static bool day_valid(const nk_alarm_day_setting *day) {
    return day->hour >= 0 && day->hour <= 23 && day->minute >= 0 && day->minute <= 59;
}

/* 時刻・スヌーズ時間・回数を確認し、不正な設定を拒否する。 */
bool nk_alarm_settings_valid(const nk_alarm_settings *settings) {
    if (settings == NULL)
        return false;
    return day_valid(&settings->weekday) && day_valid(&settings->weekend) &&
           (settings->snooze_min == 5 || settings->snooze_min == 10 ||
            settings->snooze_min == 15) &&
           settings->max_count >= 0 && settings->max_count <= 5;
}
