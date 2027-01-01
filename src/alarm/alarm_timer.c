#include "alarm_timer.h"

#include <stddef.h>

/* 設定できるスヌーズの長さかを確認する。 */
static bool valid_minutes(int minutes) {
    return minutes == 5 || minutes == 10 || minutes == 15;
}

/* NULL・負の時刻・前回より古い時刻を拒否する。 */
static bool valid_clock(const nk_alarm_timer *timer, int64_t now_ms) {
    return timer != NULL && now_ms >= 0 && now_ms >= timer->last_ms;
}

/* 設定と時刻を確認し、鳴動開始から10分後を自動停止の期限にする。 */
bool nk_alarm_timer_start(nk_alarm_timer *timer, int max_count, int snooze_min, int64_t now_ms) {
    if (!valid_clock(timer, now_ms) || !valid_minutes(snooze_min) ||
        now_ms > INT64_MAX - NK_ALARM_RING_TIMEOUT_MS)
        return false;
    if (!nk_alarm_start(&timer->alarm, max_count))
        return false;

    timer->snooze_min = snooze_min;
    timer->deadline_ms = now_ms + NK_ALARM_RING_TIMEOUT_MS;
    timer->last_ms = now_ms;
    return true;
}

/* 期限前の鳴動だけをスヌーズし、指定した分数後を再鳴動予定時刻にする。 */
bool nk_alarm_timer_snooze(nk_alarm_timer *timer, int64_t now_ms) {
    if (!valid_clock(timer, now_ms) || timer->alarm.state != NK_ALARM_RINGING ||
        !valid_minutes(timer->snooze_min) || now_ms >= timer->deadline_ms)
        return false;

    int64_t delay_ms = (int64_t)timer->snooze_min * NK_ALARM_MINUTE_MS;
    /* 再鳴動予定時刻と、その10分後まで計算できるかを、回数を増やす前に確認する。 */
    if (now_ms > INT64_MAX - delay_ms - NK_ALARM_RING_TIMEOUT_MS)
        return false;
    if (!nk_alarm_snooze(&timer->alarm))
        return false;

    timer->deadline_ms = now_ms + delay_ms;
    timer->last_ms = now_ms;
    return true;
}

/* 手動停止し、以前の期限が後から来ても再鳴動しないようにする。 */
bool nk_alarm_timer_stop(nk_alarm_timer *timer) {
    if (timer == NULL)
        return false;

    /* timerが存在することを確認済みで、内側の状態への停止は必ず成功する。 */
    (void)nk_alarm_stop(&timer->alarm);
    timer->deadline_ms = 0;
    return true;
}

/* 期限に到達した状態を処理し、待ち時間の終了か鳴動の終了を判断する。 */
bool nk_alarm_timer_update(nk_alarm_timer *timer, int64_t now_ms) {
    if (!valid_clock(timer, now_ms))
        return false;
    if (timer->alarm.state == NK_ALARM_STOPPED) {
        timer->last_ms = now_ms;
        return false;
    }
    if (timer->alarm.state != NK_ALARM_RINGING && timer->alarm.state != NK_ALARM_SNOOZED)
        return false;
    if (now_ms < timer->deadline_ms) {
        timer->last_ms = now_ms;
        return false;
    }

    if (timer->alarm.state == NK_ALARM_RINGING) {
        timer->last_ms = now_ms;
        return nk_alarm_timer_stop(timer);
    }

    /* スヌーズの期限に、再鳴動できる10分間を足す。確認が遅れても期限は延長しない。 */
    if (timer->deadline_ms > INT64_MAX - NK_ALARM_RING_TIMEOUT_MS)
        return false;
    int64_t stop_ms = timer->deadline_ms + NK_ALARM_RING_TIMEOUT_MS;
    if (now_ms >= stop_ms) {
        timer->last_ms = now_ms;
        return nk_alarm_timer_stop(timer);
    }
    if (!nk_alarm_resume(&timer->alarm))
        return false;

    timer->deadline_ms = stop_ms;
    timer->last_ms = now_ms;
    return true;
}
