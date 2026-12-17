#include "alarm_control.h"

#include "alarm_schedule.h"

#include <stddef.h>

// 停止依頼の成否を記録する。タイマーの確定は呼び出し元で行う。
static bool request_stop(nk_alarm_control *control, bool cancel_snooze) {
    bool accepted = control->ops.stop != NULL &&
                    control->ops.stop(control->alarm_id, cancel_snooze, control->userdata);

    control->stop_failed = !accepted;
    return accepted;
}

// 時刻の加算で桁あふれしないように、次の再試行時刻を決める。
static int64_t next_retry_ms(int64_t now_ms) {
    return now_ms > INT64_MAX - NK_ALARM_STOP_RETRY_MS ? INT64_MAX
                                                       : now_ms + NK_ALARM_STOP_RETRY_MS;
}

// 到来したアラームの情報と、実際の停止・再予約の操作先を保持する。
bool nk_alarm_control_start(nk_alarm_control *control, int id, int max_count, int snooze_min,
                            int64_t now_ms, const nk_alarm_control_ops *ops, void *userdata) {
    if (control == NULL || ops == NULL || ops->stop == NULL || id < 1 || id > 99999 || now_ms < 0 ||
        now_ms < control->last_checked_ms)
        return false;

    nk_alarm_timer timer = control->timer;

    if (!nk_alarm_timer_start(&timer, max_count, snooze_min, now_ms))
        return false;

    *control = (nk_alarm_control){.timer = timer,
                                  .alarm_id = id,
                                  .ops = *ops,
                                  .userdata = userdata,
                                  .last_checked_ms = now_ms};

    return true;
}

// 元のタイマーを変更せず、スヌーズ可能かを既存の判断処理で確認する。
bool nk_alarm_control_can_snooze(const nk_alarm_control *control, int64_t now_ms) {
    if (control == NULL || control->ops.snooze == NULL || now_ms < control->last_checked_ms)
        return false;

    nk_alarm_timer timer = control->timer;
    return nk_alarm_timer_snooze(&timer, now_ms);
}

// 停止を依頼し、成功した場合だけタイマーを停止状態にする。
bool nk_alarm_control_stop(nk_alarm_control *control) {
    if (control == NULL)
        return false;

    if (control->timer.alarm.state == NK_ALARM_STOPPED) {
        control->stop_failed = false;
        control->snooze_failed = false;
        control->retry_at_ms = 0;
        return true;
    }

    if (control->timer.alarm.state != NK_ALARM_RINGING &&
        control->timer.alarm.state != NK_ALARM_SNOOZED)
        return false;

    bool cancel_snooze = control->timer.alarm.state == NK_ALARM_SNOOZED;

    if (!request_stop(control, cancel_snooze))
        return false;

    (void)nk_alarm_timer_stop(&control->timer);
    control->snooze_failed = false;
    control->retry_at_ms = 0;
    return true;
}

// 仮のタイマーで次回を計算し、再予約が成功してから状態を確定する。
bool nk_alarm_control_snooze(nk_alarm_control *control, int64_t utc_now_ms, int64_t now_ms) {
    if (control == NULL || control->ops.snooze == NULL || utc_now_ms < 0 ||
        now_ms < control->last_checked_ms)
        return false;

    nk_alarm_timer timer = control->timer;

    if (!nk_alarm_timer_snooze(&timer, now_ms))
        return false;

    int64_t next_utc_ms;

    if (!nk_alarm_schedule_time(utc_now_ms, now_ms, timer.deadline_ms, &next_utc_ms))
        return false;

    control->last_checked_ms = now_ms;

    bool snooze_allowed = nk_alarm_can_snooze(timer.alarm.used_count, timer.alarm.max_count);

    if (!control->ops.snooze(control->alarm_id, next_utc_ms, snooze_allowed, control->userdata)) {
        control->snooze_failed = true;
        return false;
    }

    control->timer = timer;
    control->stop_failed = false;
    control->snooze_failed = false;
    control->retry_at_ms = 0;
    return true;
}

// 再鳴動と10分停止を確認し、自動停止の失敗時は1秒後に再試行する。
bool nk_alarm_control_update(nk_alarm_control *control, int64_t now_ms, bool *out_changed) {
    if (out_changed == NULL)
        return false;

    *out_changed = false;

    if (control == NULL || now_ms < 0 || now_ms < control->last_checked_ms)
        return false;

    int64_t previous_checked_ms = control->last_checked_ms;
    control->last_checked_ms = now_ms;

    nk_alarm_timer timer = control->timer;
    bool changed = nk_alarm_timer_update(&timer, now_ms);

    if (!changed) {
        control->timer = timer;
        return true;
    }

    if (timer.alarm.state == NK_ALARM_STOPPED) {
        if (control->retry_at_ms != 0 &&
            (now_ms < control->retry_at_ms || now_ms == previous_checked_ms))
            return false;

        // 期限が過ぎた自動停止では、次の日などの予約を取り消さない。
        if (!request_stop(control, false)) {
            control->retry_at_ms = next_retry_ms(now_ms);
            return false;
        }
    }

    control->timer = timer;
    control->stop_failed = false;
    control->snooze_failed = false;
    control->retry_at_ms = 0;
    *out_changed = true;
    return true;
}
