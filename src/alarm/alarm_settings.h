#ifndef NK_ALARM_SETTINGS_H
#define NK_ALARM_SETTINGS_H

#include <stdbool.h>

typedef struct nk_alarm_day_setting {
    bool enabled;
    int hour;
    int minute;
} nk_alarm_day_setting;

typedef struct nk_alarm_settings {
    nk_alarm_day_setting weekday;
    nk_alarm_day_setting weekend;
    int snooze_min;
    int max_count;
} nk_alarm_settings;

/* 平日は6:30に有効、休日は無効、スヌーズは5分・3回の初期値を返す。 */
nk_alarm_settings nk_alarm_settings_default(void);

/* 無効な日の時刻も含めて設定の範囲を確認する。値の書き換えは行わない。 */
bool nk_alarm_settings_valid(const nk_alarm_settings *settings);

#endif
