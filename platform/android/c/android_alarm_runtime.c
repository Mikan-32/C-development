#include "android_alarm_runtime.h"

#include "alarm_control.h"
#include "alarm_schedule.h"
#include "android_accel.h"
#include "android_alarm_events.h"
#include "android_alarm_schedule.h"
#include "android_bridge.h"
#include "android_night_service.h"
#include "automode.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_mutex.h>
#include <stddef.h>

// 通常予約と、実際に鳴っている通知・スヌーズ予約の関係を保持する。
typedef struct alarm_route {
    int base_id;
    int snooze_id;
    int ringing_id;
    bool known;
    bool pending;
    bool cancel_retry;
    bool operation_failed;
    int64_t retry_at_ms;
    int64_t next_utc_ms;
    bool stop_requested;
    bool save_pending;
    int64_t save_retry_at_ms;
    nk_alarm_checkpoint stop_checkpoint;

    // 手動停止の意図と、同じ回の終了処理を二重に行わないための状態。
    bool wake_requested;
    bool stop_effect_pending;
    bool stop_effect_done;
    int64_t notice_retry_at_ms;
} alarm_route;

static alarm_route routes[2] = {{.base_id = NK_ANDROID_USER_ALARM_ID,
                                 .snooze_id = NK_ANDROID_USER_SNOOZE_ID,
                                 .ringing_id = NK_ANDROID_USER_ALARM_ID},
                                {.base_id = NK_AUTOMODE_SCHED_ID_ALARM,
                                 .snooze_id = NK_ANDROID_AUTO_SNOOZE_ID,
                                 .ringing_id = NK_AUTOMODE_SCHED_ID_ALARM}};

// runtime_mutexで保護し、処理中の経過時刻として使用する。
static int64_t processing_ms;

// 手動アラームと自動モードのアラームを別々に保持する。
static nk_alarm_control controls[2];

// UIを破棄しても、ヘッドレス処理で使うためプロセス内に保持する。
static SDL_InitState runtime_init;
static SDL_Mutex *runtime_mutex;

static nk_alarm_settings next_settings;
static bool settings_ready;

// 複数のスレッドが同時に来ても、mutexは一度だけ作ってから取得する。
static bool lock_runtime(void) {
    if (SDL_ShouldInit(&runtime_init)) {
        SDL_Mutex *created = SDL_CreateMutex();

        if (created == NULL) {
            SDL_SetInitialized(&runtime_init, false);
            return false;
        }

        runtime_mutex = created;
        SDL_SetInitialized(&runtime_init, true);
    }

    SDL_LockMutex(runtime_mutex);
    return true;
}

// Android側への依頼に失敗した場合だけログを残す。
static bool check_result(nk_result result, const char *operation, int id) {
    if (result == NK_OK)
        return true;

    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "NkAlarm: %s: id=%d result=%d", operation, id,
                 (int)result);

    return false;
}

// 通常とスヌーズの予約IDを、同じ制御番号へ対応付ける。
static int route_index(int id) {
    for (int i = 0; i < 2; ++i)
        if (id == routes[i].base_id || id == routes[i].snooze_id)
            return i;

    return -1;
}

// 対象の予約IDから、対応するアラーム制御を選ぶ。
static nk_alarm_control *find_control(int id) {
    int index = route_index(id);
    return index < 0 ? NULL : &controls[index];
}

// このC実装が扱うアラームの予約IDかを確認する。
bool nk_android_alarm_runtime_accepts_id(int alarm_id) {
    return route_index(alarm_id) >= 0;
}

// 時計の取得を橋渡しAPIへ任せ、テストでは時計を差し替えられるようにする。
static bool read_utc_ms(int64_t *out_ms) {
    return nk_android_bridge_alarm_utc_ms(out_ms) == NK_OK;
}

// スヌーズ専用の予約だけを取り消す。失敗した場合は1秒後に再試行する。
static bool cancel_snooze(alarm_route *route) {
    if (!check_result(nk_android_bridge_alarm_cancel(route->snooze_id), "Cancel snooze failed",
                      route->snooze_id)) {
        route->cancel_retry = true;
        route->retry_at_ms = processing_ms > INT64_MAX - NK_ALARM_STOP_RETRY_MS
                                 ? INT64_MAX
                                 : processing_ms + NK_ALARM_STOP_RETRY_MS;
        return false;
    }

    route->pending = false;
    route->cancel_retry = false;
    route->retry_at_ms = 0;
    route->next_utc_ms = 0;
    return true;
}

// 停止記録の保存が失敗した場合に、次の再試行時刻を決める。
static void retry_stop_save_later(alarm_route *route) {
    route->save_retry_at_ms = processing_ms > INT64_MAX - NK_ALARM_STOP_RETRY_MS
                                  ? INT64_MAX
                                  : processing_ms + NK_ALARM_STOP_RETRY_MS;
}

// 未保存の停止記録だけを書き込む。成功するまで同じ記録を保持する。
static bool flush_stop_checkpoint(alarm_route *route) {
    if (!route->save_pending)
        return true;

    // 時計を取得できなかった場合は、取得できるようになってから記録を作る。
    if (route->stop_checkpoint.version == 0) {
        int64_t utc_ms;
        int64_t elapsed_ms;
        if (!read_utc_ms(&utc_ms) || nk_android_bridge_alarm_elapsed_ms(&elapsed_ms) != NK_OK) {
            retry_stop_save_later(route);
            return false;
        }

        const nk_alarm_control *control = find_control(route->base_id);
        if (control->alarm_id == 0) {
            route->stop_checkpoint =
                (nk_alarm_checkpoint){.version = NK_ALARM_CHECKPOINT_VERSION,
                                      .alarm_id = route->base_id,
                                      .state = NK_ALARM_STOPPED,
                                      .snooze_min = settings_ready ? next_settings.snooze_min : 5,
                                      .saved_utc_ms = utc_ms};
        } else {
            nk_alarm_control stopped = *control;
            (void)nk_alarm_timer_stop(&stopped.timer);
            if (!nk_alarm_control_export(&stopped, utc_ms, elapsed_ms, &route->stop_checkpoint)) {
                retry_stop_save_later(route);
                return false;
            }
        }
    }

    if (!check_result(nk_android_bridge_alarm_checkpoint_write(&route->stop_checkpoint),
                      "Save stopped alarm failed", route->base_id)) {
        retry_stop_save_later(route);
        return false;
    }

    route->save_pending = false;
    route->save_retry_at_ms = 0;
    return true;
}

// 停止の意図を先に記録する。保存失敗でも、呼び出し元は鳴動停止を続ける。
static void request_stop_checkpoint(alarm_route *route) {
    if (!route->stop_requested) {
        route->stop_requested = true;
        if (!route->save_pending && nk_android_bridge_alarm_checkpoint_supported()) {
            route->save_pending = true;
            route->stop_checkpoint = (nk_alarm_checkpoint){0};
        }
    }
    (void)flush_stop_checkpoint(route);
}

// 停止記録と予約取り消しを処理し、現在の鳴動停止を依頼する。
static bool stop_ringing(int id, bool cancel_wait, void *userdata) {
    (void)id;
    alarm_route *route = userdata;
    request_stop_checkpoint(route);

    bool cancelled = true;
    if (cancel_wait || route->pending || route->cancel_retry)
        cancelled = cancel_snooze(route);

    // 取り消しや保存が失敗していても、現在の鳴動停止は依頼する。
    bool stopped = check_result(nk_android_bridge_alarm_ringing_stop(route->ringing_id),
                                "Stop ringing failed", route->ringing_id);
    if (stopped && cancelled) {
        route->operation_failed = false;

        if (!route->stop_effect_done)
            route->stop_effect_pending = true;
    }

    return stopped && cancelled;
}

// 停止状態が確定してから、手動停止の計測終了か自動停止のお知らせを一度だけ行う。
static void finish_stop_effect(int index) {
    alarm_route *route = &routes[index];

    if (!route->stop_effect_pending || route->stop_effect_done ||
        controls[index].timer.alarm.state != NK_ALARM_STOPPED || route->pending ||
        route->cancel_retry)
        return;

    if (route->wake_requested) {
        // 要求だけを渡す。保存・サービス解放や音声の操作は各担当スレッドで行う。
        nk_android_accel_request_alarm_stop();
        nk_android_bridge_request_playback_stop();
    } else {
        if (processing_ms < route->notice_retry_at_ms)
            return;

        // NOTICE_INFO=0。アラーム通知とは別のお知らせ用の通知を使う。
        if (!check_result(
                nk_android_bridge_post_notice(0, route->base_id, "アラームを止めました",
                                              "10分間操作がなかったため、自動で止めました。"),
                "Post automatic stop notice failed", route->base_id)) {
            route->notice_retry_at_ms = processing_ms > INT64_MAX - NK_ALARM_STOP_RETRY_MS
                                            ? INT64_MAX
                                            : processing_ms + NK_ALARM_STOP_RETRY_MS;
            return;
        }
    }

    route->stop_effect_pending = false;
    route->stop_effect_done = true;
    route->notice_retry_at_ms = 0;
}

// 次の状態をコピー上で作り、保存できた場合だけ予約へ進める。
static bool save_before_snooze(int id, int64_t at_utc_ms) {
    alarm_route *route = &routes[route_index(id)];
    if (route->stop_requested || !flush_stop_checkpoint(route))
        return false;

    // 保存先が未接続の間は、従来のプロセス内制御だけで動作する。
    if (!nk_android_bridge_alarm_checkpoint_supported())
        return true;

    const nk_alarm_control *control = find_control(id);
    if (control == NULL)
        return false;

    nk_alarm_control candidate = *control;
    if (candidate.timer.alarm.state == NK_ALARM_RINGING &&
        !nk_alarm_timer_snooze(&candidate.timer, processing_ms))
        return false;
    if (candidate.timer.alarm.state != NK_ALARM_SNOOZED)
        return false;

    // 早着通知の再予約では、既に使用済みの回数を増やさず保存する。
    if (candidate.timer.deadline_ms < processing_ms)
        return false;
    int64_t remaining_ms = candidate.timer.deadline_ms - processing_ms;
    if (at_utc_ms < remaining_ms)
        return false;

    // OSへ渡す期限から基準UTCを求め、保存と予約の期限を一致させる。
    nk_alarm_checkpoint checkpoint;
    if (!nk_alarm_control_export(&candidate, at_utc_ms - remaining_ms, processing_ms, &checkpoint))
        return false;

    return check_result(nk_android_bridge_alarm_checkpoint_write(&checkpoint),
                        "Save before snooze failed", id);
}

// 保存先の確認後に専用IDで予約し、現在の鳴動停止まで依頼する。
static bool reserve_snooze(int id, int64_t at_utc_ms, bool snooze_allowed, void *userdata) {
    alarm_route *route = userdata;

    if (route->cancel_retry || !save_before_snooze(id, at_utc_ms))
        return false;

    if (!check_result(nk_android_bridge_alarm_schedule(route->snooze_id, at_utc_ms, snooze_allowed,
                                                       "ねむのき", "起きる時刻です"),
                      "Schedule snooze failed", route->snooze_id)) {
        // 予約APIの失敗時にも保存済み予約が残る場合があるため、取り消す。
        (void)cancel_snooze(route);
        return false;
    }

    route->pending = true;
    route->next_utc_ms = at_utc_ms;

    if (!check_result(nk_android_bridge_alarm_ringing_stop(route->ringing_id),
                      "Stop before snooze failed", route->ringing_id)) {
        (void)cancel_snooze(route);
        return false;
    }

    return true;
}

// UIから渡された設定を保存し、次の鳴動開始時に使用する。
void nk_android_alarm_runtime_configure(const nk_alarm_settings *settings) {
    if (!nk_alarm_settings_valid(settings))
        return;

    if (!lock_runtime())
        return;
    next_settings = *settings;
    settings_ready = true;
    SDL_UnlockMutex(runtime_mutex);
}

// runtimeのロックを取得済みの呼び出し元から、一度だけ保存値を復元する。
static nk_result restore_checkpoint_locked(int index, int notification_id,
                                           const nk_alarm_checkpoint *checkpoint) {
    alarm_route *route = &routes[index];
    if (checkpoint == NULL || checkpoint->alarm_id != route->base_id)
        return NK_ERROR_ARGUMENT;
    if (checkpoint->state != NK_ALARM_STOPPED) {
        bool is_snooze = notification_id == route->snooze_id;
        if (is_snooze != (checkpoint->used_count > 0) ||
            (checkpoint->state == NK_ALARM_SNOOZED && !is_snooze))
            return NK_ERROR_ARGUMENT;
    }
    if (route->known || route->stop_requested || route->save_pending ||
        controls[index].timer.alarm.state != NK_ALARM_STOPPED)
        return NK_ERROR_NOT_RUNNING;

    int64_t utc_ms;
    int64_t elapsed_ms;
    if (!read_utc_ms(&utc_ms) || nk_android_bridge_alarm_elapsed_ms(&elapsed_ms) != NK_OK)
        return NK_ERROR_IO;

    const nk_alarm_control_ops ops = {.stop = stop_ringing, .snooze = reserve_snooze};
    nk_alarm_control restored = controls[index];

    // 停止記録には残り時間がないため、時計が戻っていても停止として引き継ぐ。
    int64_t restore_utc_ms =
        checkpoint->state == NK_ALARM_STOPPED && checkpoint->saved_utc_ms > utc_ms
            ? checkpoint->saved_utc_ms
            : utc_ms;
    if (!nk_alarm_control_restore(&restored, checkpoint, restore_utc_ms, elapsed_ms, &ops, route))
        return NK_ERROR_ARGUMENT;

    controls[index] = restored;
    route->known = true;
    route->ringing_id = notification_id;
    route->pending = checkpoint->state == NK_ALARM_SNOOZED;
    route->next_utc_ms = route->pending ? checkpoint->deadline_utc_ms : 0;
    route->cancel_retry = false;
    route->retry_at_ms = 0;
    route->operation_failed = false;
    route->stop_requested = checkpoint->state == NK_ALARM_STOPPED;
    route->wake_requested = false;
    route->stop_effect_pending = false;
    route->stop_effect_done = checkpoint->state == NK_ALARM_STOPPED;
    route->notice_retry_at_ms = 0;
    if (elapsed_ms > processing_ms)
        processing_ms = elapsed_ms;
    return NK_OK;
}

// スヌーズ通知のときだけ保存先を読む。通常アラームは新しい回として開始する。
static void load_snooze_checkpoint(int index, int notification_id) {
    alarm_route *route = &routes[index];
    if (route->known || route->stop_requested || route->save_pending ||
        notification_id != route->snooze_id || !nk_android_bridge_alarm_checkpoint_supported())
        return;

    nk_alarm_checkpoint checkpoint;
    nk_result result = nk_android_bridge_alarm_checkpoint_read(route->base_id, &checkpoint);
    if (result == NK_OK)
        result = restore_checkpoint_locked(index, notification_id, &checkpoint);

    if (result != NK_ERROR_NOT_RUNNING)
        (void)check_result(result, "Restore stored snooze failed", notification_id);
}

// 通常アラームの開始時刻と期限を保存し、通知からの復帰で使用する。
static void save_started_checkpoint(int index) {
    alarm_route *route = &routes[index];
    if (!nk_android_bridge_alarm_checkpoint_supported() || !flush_stop_checkpoint(route))
        return;

    int64_t utc_ms;
    int64_t elapsed_ms;
    nk_alarm_checkpoint checkpoint;
    if (!read_utc_ms(&utc_ms) || nk_android_bridge_alarm_elapsed_ms(&elapsed_ms) != NK_OK ||
        !nk_alarm_control_export(&controls[index], utc_ms, elapsed_ms, &checkpoint)) {
        (void)check_result(NK_ERROR_IO, "Export started alarm failed", route->base_id);
        return;
    }
    (void)check_result(nk_android_bridge_alarm_checkpoint_write(&checkpoint),
                       "Save started alarm failed", route->base_id);
}

// 通常通知では、有効な鳴動記録だけを復元する。新しい予約の到来は作らない。
static nk_result load_regular_launch(int index, int notification_id) {
    if (!nk_android_bridge_alarm_checkpoint_supported())
        return NK_ERROR_NOT_RUNNING;

    nk_alarm_checkpoint checkpoint;
    nk_result result = nk_android_bridge_alarm_checkpoint_read(routes[index].base_id, &checkpoint);
    if (result != NK_OK)
        return result;
    if (checkpoint.state != NK_ALARM_RINGING || checkpoint.used_count != 0)
        return NK_ERROR_NOT_RUNNING;

    int64_t utc_ms;
    if (!read_utc_ms(&utc_ms))
        return NK_ERROR_IO;
    if (checkpoint.deadline_utc_ms <= utc_ms)
        return NK_ERROR_NOT_RUNNING;

    return restore_checkpoint_locked(index, notification_id, &checkpoint);
}

// 鳴動を開始する。再鳴動ではstartを呼ばず、使用回数と期限を引き継ぐ。
static void handle_ring(int index, const nk_alarm_event *event) {
    nk_alarm_control *control = &controls[index];
    alarm_route *route = &routes[index];
    bool is_snooze = event->alarm_id == route->snooze_id;

    if (is_snooze && route->pending) {
        if (route->cancel_retry) {
            (void)check_result(nk_android_bridge_alarm_ringing_stop(event->alarm_id),
                               "Stop cancelled snooze failed", event->alarm_id);
            (void)cancel_snooze(route);
            return;
        }

        route->ringing_id = event->alarm_id;

        // 日時変更などで早く届いた場合は、残りの経過時間で予約し直す。
        if (control->timer.alarm.state == NK_ALARM_SNOOZED &&
            processing_ms < control->timer.deadline_ms) {
            int64_t utc_ms;
            int64_t next_ms;

            route->operation_failed =
                !read_utc_ms(&utc_ms) ||
                !nk_alarm_schedule_time(utc_ms, processing_ms, control->timer.deadline_ms,
                                        &next_ms) ||
                !reserve_snooze(route->base_id, next_ms,
                                nk_alarm_can_snooze(control->timer.alarm.used_count,
                                                    control->timer.alarm.max_count),
                                route);
            return;
        }

        route->pending = false;
        route->next_utc_ms = 0;

        bool changed = false;
        (void)nk_alarm_control_update(control, processing_ms, &changed);
        return;
    }

    if (control->timer.alarm.state != NK_ALARM_STOPPED) {
        if (event->alarm_id != route->ringing_id || control->timer.alarm.state == NK_ALARM_SNOOZED)
            (void)check_result(nk_android_bridge_alarm_ringing_stop(event->alarm_id),
                               "Stop unexpected ring failed", event->alarm_id);

        return;
    }

    // 同じプロセスで終了済みのスヌーズが遅れて届いても、開始し直さない。
    if (is_snooze && (route->known || route->stop_requested)) {
        (void)check_result(nk_android_bridge_alarm_ringing_stop(event->alarm_id),
                           "Stop expired snooze failed", event->alarm_id);
        return;
    }

    const nk_alarm_control_ops ops = {.stop = stop_ringing, .snooze = reserve_snooze};

    // プロセス再作成後に回数が不明な再鳴動は、停止操作だけを許可する。
    int maximum = settings_ready && !is_snooze ? next_settings.max_count : 0;
    int minutes = settings_ready ? next_settings.snooze_min : 5;

    if (nk_alarm_control_start(control, route->base_id, maximum, minutes, event->elapsed_ms, &ops,
                               route)) {
        route->known = true;
        route->ringing_id = event->alarm_id;
        route->operation_failed = false;
        route->stop_requested = false;
        route->wake_requested = false;
        route->stop_effect_pending = false;
        route->stop_effect_done = false;
        route->notice_retry_at_ms = 0;

        if (!is_snooze)
            save_started_checkpoint(index);
    } else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "NkAlarm: Start control failed: id=%d",
                     event->alarm_id);
        (void)check_result(nk_android_bridge_alarm_ringing_stop(event->alarm_id),
                           "Stop stale ring failed", event->alarm_id);
    }
}

// 通知と画面からの操作を、同じ制御へ渡す。
static void handle_event(const nk_alarm_event *event) {
    int index = route_index(event->alarm_id);

    if (index < 0)
        return;

    nk_alarm_control *control = &controls[index];
    alarm_route *route = &routes[index];

    if (event->elapsed_ms > processing_ms)
        processing_ms = event->elapsed_ms;

    if (event->kind != NK_ALARM_EVENT_STOP)
        load_snooze_checkpoint(index, event->alarm_id);

    if (event->kind == NK_ALARM_EVENT_RING)
        handle_ring(index, event);

    else if (event->kind == NK_ALARM_EVENT_STOP) {
        if (!route->stop_effect_done)
            route->wake_requested = true;
        if (control->timer.alarm.state == NK_ALARM_STOPPED) {
            request_stop_checkpoint(route);
            bool cancelled = true;
            if (route->pending || route->cancel_retry || !route->known)
                cancelled = cancel_snooze(route);

            bool stopped = check_result(nk_android_bridge_alarm_ringing_stop(event->alarm_id),
                                        "Stop notification failed", event->alarm_id);
            route->operation_failed = !stopped || !cancelled;
            if (stopped) {
                route->known = true;
                route->ringing_id = event->alarm_id;

                if (!route->stop_effect_done)
                    route->stop_effect_pending = true;
            }
        } else
            (void)nk_alarm_control_stop(control);

    } else if (event->kind == NK_ALARM_EVENT_SNOOZE) {
        int64_t utc_ms;
        route->operation_failed = false;

        if (route->cancel_retry || !read_utc_ms(&utc_ms) ||
            !nk_alarm_control_snooze(control, utc_ms, processing_ms))
            route->operation_failed = true;
    }
}

// 受信箱・取り消しの再試行・期限確認と、停止後の処理を直列に実行する。
nk_result nk_android_alarm_runtime_process(void) {
    if (!lock_runtime())
        return NK_ERROR_MEMORY;

    nk_result result = nk_android_bridge_alarm_elapsed_ms(&processing_ms);

    if (result == NK_OK) {
        nk_alarm_event event;

        for (unsigned int i = 0; i < NK_ALARM_EVENT_CAPACITY; ++i) {
            if (!nk_alarm_events_take(&event))
                break;

            handle_event(&event);

            int index = route_index(event.alarm_id);
            if (index >= 0)
                finish_stop_effect(index);
        }

        for (unsigned int i = 0; i < 2; ++i) {
            if (routes[i].save_pending && processing_ms >= routes[i].save_retry_at_ms)
                (void)flush_stop_checkpoint(&routes[i]);

            if (routes[i].cancel_retry && processing_ms >= routes[i].retry_at_ms)
                (void)cancel_snooze(&routes[i]);

            if (controls[i].timer.alarm.state != NK_ALARM_STOPPED) {
                bool changed = false;
                (void)nk_alarm_control_update(&controls[i], processing_ms, &changed);
            }

            finish_stop_effect((int)i);
        }
    }

    SDL_UnlockMutex(runtime_mutex);
    return result;
}

// アラーム通知からの起動を処理する。UI操作はメインループへ任せる。
nk_result nk_android_alarm_runtime_on_launch(int reason, int notification_id) {
    // NativeBridge.LAUNCH_ALARM = 1。それ以外の起動理由では状態を変更しない。
    if (reason != 1)
        return NK_OK;

    int index = route_index(notification_id);
    if (index < 0)
        return NK_ERROR_ARGUMENT;
    if (!lock_runtime())
        return NK_ERROR_MEMORY;

    alarm_route *route = &routes[index];
    nk_result result = NK_OK;
    if (notification_id == route->snooze_id) {
        int64_t elapsed_ms;
        result = nk_android_bridge_alarm_elapsed_ms(&elapsed_ms);
        if (result == NK_OK &&
            !nk_android_alarm_events_on_scheduled(notification_id, 0, elapsed_ms))
            result = NK_ERROR_IO;
    } else if (!route->known && !route->stop_requested && !route->save_pending)
        result = load_regular_launch(index, notification_id);

    SDL_UnlockMutex(runtime_mutex);
    return result == NK_OK ? nk_android_alarm_runtime_process() : result;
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

// 画面からのスヌーズも、通知ボタンと同じ受信箱へ登録する。
nk_result nk_android_alarm_runtime_snooze(int alarm_id) {
    if (find_control(alarm_id) == NULL)
        return NK_ERROR_ARGUMENT;

    int64_t now_ms;
    nk_result result = nk_android_bridge_alarm_elapsed_ms(&now_ms);

    if (result != NK_OK)
        return result;

    if (!nk_android_alarm_events_on_action(0, alarm_id, now_ms))
        return NK_ERROR_IO;

    return nk_android_alarm_runtime_process();
}

// UI用の状態をコピーし、通常予約を保護すべきかとスヌーズ可否も返す。
void nk_android_alarm_runtime_snapshot(nk_android_alarm_snapshot *out_snapshot) {
    if (out_snapshot == NULL)
        return;

    nk_android_alarm_snapshot snapshot = {0};

    if (!lock_runtime()) {
        // 初期化できない間は、通常予約を更新せず保留する。
        snapshot.busy = true;
        *out_snapshot = snapshot;
        return;
    }

    int selected = -1;

    for (int i = 0; i < 2; ++i) {
        nk_alarm_state state = controls[i].timer.alarm.state;

        snapshot.busy = snapshot.busy || state != NK_ALARM_STOPPED || routes[i].cancel_retry;

        if (state == NK_ALARM_RINGING &&
            (selected < 0 || controls[selected].timer.alarm.state != NK_ALARM_RINGING))
            selected = i;

        else if (state == NK_ALARM_SNOOZED && selected < 0)
            selected = i;
    }

    if (selected >= 0) {
        const nk_alarm_control *control = &controls[selected];
        const alarm_route *route = &routes[selected];
        int64_t now_ms;

        snapshot.alarm = control->timer.alarm;
        snapshot.alarm_id = control->alarm_id;
        snapshot.stop_failed = control->stop_failed;
        snapshot.snooze_failed = control->snooze_failed || route->operation_failed;
        snapshot.snooze_min = control->timer.snooze_min;
        snapshot.next_utc_ms = route->next_utc_ms;

        snapshot.can_snooze = !route->stop_requested && !route->save_pending &&
                              !route->cancel_retry &&
                              nk_android_bridge_alarm_elapsed_ms(&now_ms) == NK_OK &&
                              nk_alarm_control_can_snooze(control, now_ms);
    }

    SDL_UnlockMutex(runtime_mutex);

    *out_snapshot = snapshot;
}

// ロックの中で日時と経過時間を読み、保存先へ渡す値を作る。
nk_result nk_android_alarm_runtime_export(int alarm_id, nk_alarm_checkpoint *out_checkpoint) {
    int index = route_index(alarm_id);

    if (index < 0 || out_checkpoint == NULL)
        return NK_ERROR_ARGUMENT;

    if (!lock_runtime())
        return NK_ERROR_MEMORY;

    const nk_alarm_control *control = &controls[index];
    const alarm_route *route = &routes[index];
    nk_alarm_checkpoint checkpoint = {0};
    nk_result result = NK_ERROR_NOT_RUNNING;

    if (route->known) {
        int64_t utc_ms;
        int64_t elapsed_ms;
        result = NK_ERROR_IO;

        if (!route->cancel_retry && !route->operation_failed && !control->stop_failed &&
            !control->snooze_failed && read_utc_ms(&utc_ms) &&
            nk_android_bridge_alarm_elapsed_ms(&elapsed_ms) == NK_OK) {
            if (control->alarm_id == 0) {
                // 状態不明の通知を停止できた場合も、終了済みの保存値を作る。
                checkpoint = (nk_alarm_checkpoint){
                    .version = NK_ALARM_CHECKPOINT_VERSION,
                    .alarm_id = route->base_id,
                    .state = NK_ALARM_STOPPED,
                    .snooze_min = settings_ready ? next_settings.snooze_min : 5,
                    .saved_utc_ms = utc_ms};

                result = NK_OK;
            } else if (nk_alarm_control_export(control, utc_ms, elapsed_ms, &checkpoint))
                result = NK_OK;
        }
    }

    SDL_UnlockMutex(runtime_mutex);

    if (result == NK_OK)
        *out_checkpoint = checkpoint;

    return result;
}

// 外部からの復元もロック内で処理し、既存状態を上書きしない。
nk_result nk_android_alarm_runtime_restore(int notification_id,
                                           const nk_alarm_checkpoint *checkpoint) {
    int index = route_index(notification_id);
    if (index < 0 || checkpoint == NULL)
        return NK_ERROR_ARGUMENT;
    if (!lock_runtime())
        return NK_ERROR_MEMORY;

    nk_result result = restore_checkpoint_locked(index, notification_id, checkpoint);
    SDL_UnlockMutex(runtime_mutex);
    return result;
}

#if defined(NK_ANDROID_ALARM_RUNTIME_TEST)
// 単体テストの間だけ状態を初期化する。実際の起動や画面復帰では使用しない。
void nk_android_alarm_runtime_reset_for_test(void) {
    if (!lock_runtime())
        return;

    for (int i = 0; i < 2; ++i) {
        controls[i] = (nk_alarm_control){0};
        routes[i].ringing_id = routes[i].base_id;
        routes[i].known = false;
        routes[i].pending = false;
        routes[i].cancel_retry = false;
        routes[i].operation_failed = false;
        routes[i].retry_at_ms = 0;
        routes[i].next_utc_ms = 0;
        routes[i].stop_requested = false;
        routes[i].save_pending = false;
        routes[i].save_retry_at_ms = 0;
        routes[i].stop_checkpoint = (nk_alarm_checkpoint){0};
        routes[i].wake_requested = false;
        routes[i].stop_effect_pending = false;
        routes[i].stop_effect_done = false;
        routes[i].notice_retry_at_ms = 0;
    }

    processing_ms = 0;
    next_settings = (nk_alarm_settings){0};
    settings_ready = false;
    nk_alarm_events_reset_for_test();

    SDL_UnlockMutex(runtime_mutex);
}
#endif
