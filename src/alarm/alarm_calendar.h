#ifndef NK_ALARM_CALENDAR_H
#define NK_ALARM_CALENDAR_H

#include "alarm_settings.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct nk_alarm_calendar {
    int64_t utc_now_ms;
    int weekday;
    int64_t weekday_ms[7];
    int64_t weekend_ms[7];
} nk_alarm_calendar;

/*
 * 現在のUTCミリ秒と端末のタイムゾーンから、今日を含む7日分の候補を作る。
 * 曜日は日曜=0〜土曜=6。配列の0番が今日、6番が6日後。
 * 時計の取得とOSへの予約は呼び出し側が行う。
 * 日時の正規化と夏時間の判定には、C標準ライブラリのmktimeを使用する。
 * 成功した場合だけout_calendarを書き換える。
 */

// 保存済みの時刻設定を、日ごとのUTCミリ秒へ変換する。
bool nk_alarm_calendar_make(const nk_alarm_settings *settings, int64_t utc_now_ms,
                            nk_alarm_calendar *out_calendar);

#endif
