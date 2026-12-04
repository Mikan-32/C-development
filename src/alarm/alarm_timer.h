#ifndef NK_ALARM_TIMER_H
#define NK_ALARM_TIMER_H

#include "alarm.h"

#include <stdint.h>

#define NK_ALARM_MINUTE_MS       INT64_C(60000)
#define NK_ALARM_RING_TIMEOUT_MS INT64_C(600000)

/*
 * nk_alarm_timer timer = {0}; で初期化する。メンバーは呼び出し側では読み取り専用。
 * alarmには前回作った状態と使用回数を保持する。操作はこのヘッダーの関数で行う。
 * deadline_msは鳴動中なら自動停止時刻、スヌーズ待ちなら再鳴動予定時刻。停止中は0。
 * now_msには同じ基準で増加する経過ミリ秒を渡す（日時や時差ではない）。
 * 時計の取得・音の再生・Androidへの予約は行わない。操作は直列に呼ぶ。
 */
typedef struct nk_alarm_timer {
    nk_alarm alarm;
    int snooze_min;
    int64_t deadline_ms;
    int64_t last_ms;
} nk_alarm_timer;

/* 停止中から鳴動を開始する。スヌーズは5・10・15分。引数が不正なら変更せずfalse。 */
bool nk_alarm_timer_start(nk_alarm_timer *timer, int max_count, int snooze_min, int64_t now_ms);

/*
 * 鳴動中で上限未満ならスヌーズ待ちにし、使用回数を増やして次の期限を設定する。
 * 10分の期限に達した場合は拒否し、停止への変更はupdateで行う。拒否時は変更しない。
 */
bool nk_alarm_timer_snooze(nk_alarm_timer *timer, int64_t now_ms);

/* 手動で停止し、期限を0にする。使用回数は残す。停止済みも成功、NULLだけfalse。 */
bool nk_alarm_timer_stop(nk_alarm_timer *timer);

/*
 * 期限を確認し、再鳴動または自動停止に状態が変わった場合だけtrue。
 * 有効な時刻で確認したらlast_msを更新する。NULL・負の時刻・時刻の逆行は変更せずfalse。
 * 遅れて確認しても再鳴動予定時刻からの10分を延長せず、既に過ぎていれば直接停止する。
 * アプリ側は定期的に、また操作前にも呼ぶ。trueの後はalarm.stateを見て音などを操作する。
 */
bool nk_alarm_timer_update(nk_alarm_timer *timer, int64_t now_ms);

#endif
