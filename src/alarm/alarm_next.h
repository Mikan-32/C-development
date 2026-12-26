#ifndef NK_ALARM_NEXT_H
#define NK_ALARM_NEXT_H

#include "alarm_settings.h"

#include <stdbool.h>
#include <stdint.h>

/* 指定日の時・分を、端末のタイムゾーンでUTCミリ秒へ変換する処理の型。 */
typedef bool (*nk_alarm_time_resolver)(void *context, int days_ahead, int hour, int minute,
                                       int64_t *out_utc_ms);

typedef struct nk_alarm_next {
    bool enabled;
    int days_ahead;
    int weekday;
    int hour;
    int minute;
    int64_t at_utc_ms;
} nk_alarm_next;

/*
 * 今日を含む7日間から、現在時刻より後の候補を探す。曜日は日曜=0〜土曜=6。
 * 月〜金はweekday、土日はweekendを使う。祝日の判定はしない。
 *
 * resolveは「今日から何日後の何時何分か」をUTCミリ秒へ変換する。
 * 例：days_ahead=1は翌日であり、現在時刻へ24時間を足す意味ではない。
 * 変換元の今日・曜日・現在時刻は、呼び出し側で同じ日時とタイムゾーンにそろえる。
 * resolveがfalseを返した場合は変換失敗。contextはそのまま渡す。
 * この関数はOSの時計、タイムゾーン、予約のAPIを直接呼ばない。
 *
 * 成功時だけout_nextを書き換える。両方オフの場合はenabled=falseで成功する。
 * 時刻が現在と同じ場合は過ぎた候補として扱い、次の日以降を探す。
 */

/* 設定と曜日から候補を選び、日時変換の結果が未来であることを確認する。 */
bool nk_alarm_next_find(const nk_alarm_settings *settings, int today_weekday, int64_t utc_now_ms,
                        nk_alarm_time_resolver resolve, void *context, nk_alarm_next *out_next);

#endif
