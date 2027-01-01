#ifndef NK_ALARM_SCHEDULE_H
#define NK_ALARM_SCHEDULE_H

#include <stdbool.h>
#include <stdint.h>

/*
 * 同時点で取得したUTC時刻と経過時間を渡す。
 * deadline_msは経過時間の期限で、elapsed_now_msより後でなければならない。
 * 成功時だけout_utc_msを書き換える。時計の取得やOSへの予約は行わない。
 * この変換後に端末の日時が変更された場合の予約更新は、呼び出し側で行う。
 */
bool nk_alarm_schedule_time(int64_t utc_now_ms, int64_t elapsed_now_ms, int64_t deadline_ms,
                            int64_t *out_utc_ms);

#endif
