#include "alarm_control.h"

#include "alarm_schedule.h"

#include <limits.h>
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

// 保存形式・状態・使用回数・期限の範囲を検証する。
static bool valid_checkpoint(const nk_alarm_checkpoint *checkpoint) {
    if (checkpoint == NULL || checkpoint->version != NK_ALARM_CHECKPOINT_VERSION ||
        checkpoint->alarm_id < 1 || checkpoint->alarm_id > 99999 || checkpoint->max_count < 0 ||
        checkpoint->max_count > 5 || checkpoint->used_count < 0 ||
        checkpoint->used_count > checkpoint->max_count ||
        (checkpoint->snooze_min != 5 && checkpoint->snooze_min != 10 &&
         checkpoint->snooze_min != 15) ||
        checkpoint->saved_utc_ms < 0 || checkpoint->deadline_utc_ms < 0)
        return false;

    if (checkpoint->state == NK_ALARM_STOPPED)
        return checkpoint->deadline_utc_ms == 0;

    if (checkpoint->state != NK_ALARM_RINGING && checkpoint->state != NK_ALARM_SNOOZED)
        return false;

    if (checkpoint->state == NK_ALARM_SNOOZED && checkpoint->used_count == 0)
        return false;

    int64_t maximum_ms = checkpoint->state == NK_ALARM_RINGING
                             ? NK_ALARM_RING_TIMEOUT_MS
                             : (int64_t)checkpoint->snooze_min * NK_ALARM_MINUTE_MS;

    return checkpoint->deadline_utc_ms <= checkpoint->saved_utc_ms ||
           checkpoint->deadline_utc_ms - checkpoint->saved_utc_ms <= maximum_ms;
}

// 経過時間の期限をUTCへ変換し、保存用の値だけを書き出す。
bool nk_alarm_control_export(const nk_alarm_control *control, int64_t utc_now_ms,
                             int64_t elapsed_now_ms, nk_alarm_checkpoint *out_checkpoint) {
    if (control == NULL || out_checkpoint == NULL || utc_now_ms < 0 || elapsed_now_ms < 0 ||
        elapsed_now_ms < control->last_checked_ms || elapsed_now_ms < control->timer.last_ms)
        return false;

    nk_alarm_checkpoint checkpoint = {.version = NK_ALARM_CHECKPOINT_VERSION,
                                      .alarm_id = control->alarm_id,
                                      .state = control->timer.alarm.state,
                                      .used_count = control->timer.alarm.used_count,
                                      .max_count = control->timer.alarm.max_count,
                                      .snooze_min = control->timer.snooze_min,
                                      .saved_utc_ms = utc_now_ms};

    if (checkpoint.state != NK_ALARM_STOPPED) {
        int64_t deadline_ms = control->timer.deadline_ms;

        if (deadline_ms < 0)
            return false;

        if (deadline_ms >= elapsed_now_ms) {
            int64_t remaining_ms = deadline_ms - elapsed_now_ms;

            if (utc_now_ms > INT64_MAX - remaining_ms)
                return false;

            checkpoint.deadline_utc_ms = utc_now_ms + remaining_ms;
        } else {
            int64_t late_ms = elapsed_now_ms - deadline_ms;

            if (utc_now_ms < late_ms)
                return false;

            checkpoint.deadline_utc_ms = utc_now_ms - late_ms;
        }
    }

    if (!valid_checkpoint(&checkpoint))
        return false;

    *out_checkpoint = checkpoint;
    return true;
}

// 保存されたUTC期限を、新しい経過時間の基準へ変換して復元する。
bool nk_alarm_control_restore(nk_alarm_control *control, const nk_alarm_checkpoint *checkpoint,
                              int64_t utc_now_ms, int64_t elapsed_now_ms,
                              const nk_alarm_control_ops *ops, void *userdata) {
    if (control == NULL || !valid_checkpoint(checkpoint) || ops == NULL || ops->stop == NULL ||
        utc_now_ms < checkpoint->saved_utc_ms || elapsed_now_ms < 0 ||
        control->timer.alarm.state != NK_ALARM_STOPPED ||
        elapsed_now_ms < control->last_checked_ms || elapsed_now_ms < control->timer.last_ms)
        return false;

    nk_alarm_timer timer = {.alarm = {.state = checkpoint->state,
                                      .used_count = checkpoint->used_count,
                                      .max_count = checkpoint->max_count},
                            .snooze_min = checkpoint->snooze_min,
                            .last_ms = elapsed_now_ms};

    if (timer.alarm.state != NK_ALARM_STOPPED) {
        int64_t remaining_ms = 0;

        if (checkpoint->deadline_utc_ms > utc_now_ms)
            remaining_ms = checkpoint->deadline_utc_ms - utc_now_ms;

        else if (timer.alarm.state == NK_ALARM_SNOOZED) {
            int64_t late_ms = utc_now_ms - checkpoint->deadline_utc_ms;

            if (late_ms < NK_ALARM_RING_TIMEOUT_MS)
                remaining_ms = NK_ALARM_RING_TIMEOUT_MS - late_ms;

            timer.alarm.state = NK_ALARM_RINGING;
        }

        if (elapsed_now_ms > INT64_MAX - remaining_ms)
            return false;

        timer.deadline_ms = elapsed_now_ms + remaining_ms;

        if (timer.alarm.state == NK_ALARM_SNOOZED &&
            timer.deadline_ms > INT64_MAX - NK_ALARM_RING_TIMEOUT_MS)
            return false;
    }

    *control = (nk_alarm_control){.timer = timer,
                                  .alarm_id = checkpoint->alarm_id,
                                  .ops = *ops,
                                  .userdata = userdata,
                                  .last_checked_ms = elapsed_now_ms};

    return true;
}

// ポインタや構造体の余白を含めず、決められた順序で8項目だけを書き出す。
bool nk_alarm_checkpoint_encode(const nk_alarm_checkpoint *checkpoint, int64_t *out_values,
                                size_t value_count) {
    if (out_values == NULL || value_count != NK_ALARM_CHECKPOINT_FIELDS ||
        !valid_checkpoint(checkpoint))
        return false;

    const int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {
        checkpoint->version,         checkpoint->alarm_id,    checkpoint->state,
        checkpoint->used_count,      checkpoint->max_count,   checkpoint->snooze_min,
        checkpoint->deadline_utc_ms, checkpoint->saved_utc_ms};

    for (size_t i = 0; i < NK_ALARM_CHECKPOINT_FIELDS; ++i)
        out_values[i] = values[i];

    return true;
}

// intに変換する前に範囲を確認し、全項目が正しい場合だけ出力を更新する。
bool nk_alarm_checkpoint_decode(const int64_t *values, size_t value_count,
                                nk_alarm_checkpoint *out_checkpoint) {
    if (values == NULL || out_checkpoint == NULL || value_count != NK_ALARM_CHECKPOINT_FIELDS)
        return false;

    for (size_t i = 0; i < 6; ++i)
        if (values[i] < INT_MIN || values[i] > INT_MAX)
            return false;

    nk_alarm_checkpoint checkpoint = {.version = (int)values[0],
                                      .alarm_id = (int)values[1],
                                      .state = (nk_alarm_state)values[2],
                                      .used_count = (int)values[3],
                                      .max_count = (int)values[4],
                                      .snooze_min = (int)values[5],
                                      .deadline_utc_ms = values[6],
                                      .saved_utc_ms = values[7]};

    if (!valid_checkpoint(&checkpoint))
        return false;

    *out_checkpoint = checkpoint;
    return true;
}
