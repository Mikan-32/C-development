#include "android_alarm_runtime.h"

#include "alarm_control.h"
#include "android_alarm_events.h"
#include "android_alarm_schedule.h"
#include "android_bridge.h"
#include "automode.h"

#include <android/log.h>
#include <pthread.h>
#include <stddef.h>

// 手動アラームと自動モードのアラームを別々に保持する。
static nk_alarm_control controls[2];

// JNI側と画面側が同時に状態を書き換えないようにする。
static pthread_mutex_t runtime_mutex = PTHREAD_MUTEX_INITIALIZER;

static nk_alarm_settings next_settings;
static bool settings_ready;

// Android側への依頼に失敗した場合だけログを残す。
static bool check_result(nk_result result, const char *operation, int id) {
    if (result == NK_OK)
        return true;

    (void)__android_log_print(ANDROID_LOG_ERROR, "NkAlarm", "%s: id=%d result=%d", operation, id,
                              (int)result);
    return false;
}

// 対象の予約IDから、対応するアラーム制御を選ぶ。
static nk_alarm_control *find_control(int id) {
    if (id == NK_ANDROID_USER_ALARM_ID)
        return &controls[0];

    if (id == NK_AUTOMODE_SCHED_ID_ALARM)
        return &controls[1];

    return NULL;
}

// 予約取り消しが必要な場合は先に取り消し、続いて鳴動停止を依頼する。
static bool stop_ringing(int id, bool cancel_snooze, void *userdata) {
    (void)userdata;

    if (cancel_snooze &&
        !check_result(nk_android_bridge_alarm_cancel(id), "Cancel snooze failed", id))
        return false;

    return check_result(nk_android_bridge_alarm_ringing_stop(id), "Stop ringing failed", id);
}

// UIから渡された設定を保存し、次の鳴動開始時に使用する。
void nk_android_alarm_runtime_configure(const nk_alarm_settings *settings) {
    if (!nk_alarm_settings_valid(settings))
        return;

    (void)pthread_mutex_lock(&runtime_mutex);
    next_settings = *settings;
    settings_ready = true;
    (void)pthread_mutex_unlock(&runtime_mutex);
}

// 受信した操作を制御へ渡す。呼び出し元がmutexを取得してから使用する。
static void handle_event(const nk_alarm_event *event) {
    nk_alarm_control *control = find_control(event->alarm_id);

    if (control == NULL)
        return;

    if (event->kind == NK_ALARM_EVENT_RING) {
        // 通知が重複しても、使用回数や10分の期限を初期化し直さない。
        if (control->timer.alarm.state != NK_ALARM_STOPPED)
            return;

        const nk_alarm_control_ops ops = {.stop = stop_ringing};

        // 保存設定をまだ受け取っていない場合は、停止操作だけを扱う。
        int max_count = settings_ready ? next_settings.max_count : 0;
        int snooze_min = settings_ready ? next_settings.snooze_min : 5;

        if (!nk_alarm_control_start(control, event->alarm_id, max_count, snooze_min,
                                    event->elapsed_ms, &ops, NULL))
            (void)__android_log_print(ANDROID_LOG_ERROR, "NkAlarm", "Start control failed: id=%d",
                                      event->alarm_id);

    } else if (event->kind == NK_ALARM_EVENT_STOP) {
        if (control->timer.alarm.state == NK_ALARM_STOPPED) {
            // プロセス再作成などで状態がなくても、通知からの停止依頼は実行する。
            (void)stop_ringing(event->alarm_id, false, NULL);
        } else
            (void)nk_alarm_control_stop(control);

    } else if (event->kind == NK_ALARM_EVENT_SNOOZE)
        (void)__android_log_print(ANDROID_LOG_WARN, "NkAlarm", "Snooze is not connected yet: id=%d",
                                  event->alarm_id);
}

// 受信箱を取り出してから期限を確認し、操作と期限の変更を直列に実行する。
nk_result nk_android_alarm_runtime_process(void) {
    (void)pthread_mutex_lock(&runtime_mutex);

    int64_t now_ms = 0;
    nk_result result = nk_android_bridge_alarm_elapsed_ms(&now_ms);

    if (result == NK_OK) {
        nk_alarm_event event;

        for (unsigned int i = 0; i < NK_ALARM_EVENT_CAPACITY; ++i) {
            if (!nk_alarm_events_take(&event))
                break;

            handle_event(&event);
        }

        for (unsigned int i = 0; i < 2; ++i) {
            // 未開始の制御の時刻を進め、遅れて届いた鳴動通知を拒否しないようにする。
            if (controls[i].timer.alarm.state == NK_ALARM_STOPPED)
                continue;

            bool changed = false;
            (void)nk_alarm_control_update(&controls[i], now_ms, &changed);
        }
    }

    (void)pthread_mutex_unlock(&runtime_mutex);
    return result;
}

// 画面からの停止も、通知ボタンと同じ受信箱へ登録する。
nk_result nk_android_alarm_runtime_stop(int alarm_id) {
    if (find_control(alarm_id) == NULL)
        return NK_ERROR_ARGUMENT;

    int64_t now_ms = 0;
    nk_result result = nk_android_bridge_alarm_elapsed_ms(&now_ms);

    if (result != NK_OK)
        return result;

    if (!nk_android_alarm_events_on_action(1, alarm_id, now_ms))
        return NK_ERROR_IO;

    return nk_android_alarm_runtime_process();
}

// JNI側の制御を直接参照させず、UI用の独立したコピーを渡す。
void nk_android_alarm_runtime_snapshot(nk_android_alarm_snapshot *out_snapshot) {
    if (out_snapshot == NULL)
        return;

    nk_android_alarm_snapshot snapshot = {0};

    (void)pthread_mutex_lock(&runtime_mutex);

    for (unsigned int i = 0; i < 2; ++i) {
        const nk_alarm_control *control = &controls[i];

        if (control->timer.alarm.state == NK_ALARM_RINGING) {
            snapshot.alarm = control->timer.alarm;
            snapshot.alarm_id = control->alarm_id;
            snapshot.stop_failed = control->stop_failed;
            break;
        }
    }

    (void)pthread_mutex_unlock(&runtime_mutex);

    *out_snapshot = snapshot;
}
