#include "nk_app_state.h"

#include "data_recovery.h"
#include "nk_db.h"
#include "nk_events.h"
#include "nk_ui_store.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static struct {
    SDL_Mutex *lock;
    nk_app_state_snapshot data;
    bool initialized;
    bool analysis_worker_busy;
    int64_t base_epoch_ms;
    nk_app_platform_ops platform_ops;
    bool has_platform_ops;
} s_state;

void nk_app_state_set_platform_ops(const nk_app_platform_ops *ops) {
    if (s_state.lock == NULL) {
        s_state.lock = SDL_CreateMutex();
    }
    if (s_state.lock != NULL) {
        SDL_LockMutex(s_state.lock);
    }
    if (ops != NULL) {
        s_state.platform_ops = *ops;
        s_state.has_platform_ops = true;
    } else {
        memset(&s_state.platform_ops, 0, sizeof(s_state.platform_ops));
        s_state.has_platform_ops = false;
    }
    if (s_state.lock != NULL) {
        SDL_UnlockMutex(s_state.lock);
    }
}

static void copy_str(char *dst, size_t dst_size, const char *src) {
    if (dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, dst_size, "%s", src);
}

static int64_t wall_clock_ms(void) {
    SDL_Time sdl_ns = 0;
    if (SDL_GetCurrentTime(&sdl_ns) && sdl_ns > 0) {
        return (int64_t)(sdl_ns / INT64_C(1000000));
    }
    return (int64_t)time(NULL) * INT64_C(1000);
}

static void ensure_init(void) {
    if (!s_state.initialized) {
        nk_app_state_init();
    }
}

static void lock_state(void) {
    if (s_state.lock != NULL) {
        SDL_LockMutex(s_state.lock);
    }
}

static void unlock_state(void) {
    if (s_state.lock != NULL) {
        SDL_UnlockMutex(s_state.lock);
    }
}

static void format_hm_from_ms(int64_t utc_ms, char *out_buf, size_t buf_size) {
    time_t sec = (time_t)(utc_ms / INT64_C(1000));
    struct tm tm_val;
    memset(&tm_val, 0, sizeof(tm_val));
#if defined(_WIN32)
    (void)localtime_s(&tm_val, &sec);
#else
    const struct tm *ptm = localtime(&sec);
    if (ptm != NULL) {
        tm_val = *ptm;
    }
#endif
    (void)snprintf(out_buf, buf_size, "%d:%02d", tm_val.tm_hour, tm_val.tm_min);
}

void nk_app_state_init(void) {
    if (s_state.lock == NULL) {
        s_state.lock = SDL_CreateMutex();
    }
    lock_state();
    memset(&s_state.data, 0, sizeof(s_state.data));
    s_state.analysis_worker_busy = false;
    s_state.base_epoch_ms = wall_clock_ms();

    s_state.data.tracking = NK_TRACK_IDLE;
    s_state.data.analysis_state = NK_ANALYSIS_RUN_IDLE;
    s_state.data.battery_pct = 64;
    s_state.data.battery_charging = true;
    s_state.data.battery_low_warning = false;
    s_state.data.battery_override = false;
    s_state.data.perm_mic = true;
    s_state.data.perm_notif = true;
    s_state.data.perm_exact_alarm = true;
    s_state.data.perm_fsi = true;
    s_state.data.auto_paused = false;
    copy_str(s_state.data.auto_pause_reason, sizeof(s_state.data.auto_pause_reason),
             "カーテンにつながりません");
    copy_str(s_state.data.interrupted_gap_text, sizeof(s_state.data.interrupted_gap_text),
             "3:10〜4:40");
    s_state.data.debug_state = NK_UX7_NONE;
    s_state.data.debug_ai2_q = 0;
    s_state.data.debug_curtain_err = NK_CURTAIN_API_ERR_DEVICE;
    s_state.data.now_ms = s_state.base_epoch_ms;
    s_state.initialized = true;
    unlock_state();
}

void nk_app_state_deinit(void) {
    if (s_state.lock != NULL) {
        SDL_DestroyMutex(s_state.lock);
        s_state.lock = NULL;
    }
    memset(&s_state.data, 0, sizeof(s_state.data));
    s_state.initialized = false;
    s_state.analysis_worker_busy = false;
}

void nk_app_state_get(nk_app_state_snapshot *out_snap) {
    ensure_init();
    if (out_snap == NULL) {
        return;
    }
    lock_state();
    s_state.data.now_ms = wall_clock_ms() + s_state.data.time_offset_ms;
    *out_snap = s_state.data;
    unlock_state();
}

int64_t nk_app_state_now_ms(void) {
    ensure_init();
    lock_state();
    int64_t t = wall_clock_ms() + s_state.data.time_offset_ms;
    s_state.data.now_ms = t;
    unlock_state();
    return t;
}

void nk_app_state_fast_forward_ms(int64_t delta_ms) {
    ensure_init();
    lock_state();
    s_state.data.time_offset_ms += delta_ms;
    s_state.data.now_ms = wall_clock_ms() + s_state.data.time_offset_ms;
    int64_t off_min = s_state.data.time_offset_ms / INT64_C(60000);
    unlock_state();
    (void)nk_events_push(NK_EVENT_DEBUG_OVERRIDE, (int32_t)off_min, (intptr_t)1);
}

void nk_app_state_reset_clock(void) {
    ensure_init();
    lock_state();
    s_state.data.time_offset_ms = 0;
    s_state.data.now_ms = wall_clock_ms();
    unlock_state();
    (void)nk_events_push(NK_EVENT_DEBUG_OVERRIDE, 0, (intptr_t)1);
}

void nk_app_state_format_clock(int64_t utc_ms, char *out_buf, size_t buf_size) {
    if (out_buf == NULL || buf_size == 0) {
        return;
    }
    format_hm_from_ms(utc_ms, out_buf, buf_size);
}

void nk_app_state_refresh_battery(void) {
    ensure_init();
    lock_state();
    bool overridden = s_state.data.battery_override;
    unlock_state();
    if (overridden) {
        return;
    }

    int secs = -1;
    int pct = -1;
    SDL_PowerState ps = SDL_GetPowerInfo(&secs, &pct);
    (void)secs;

    bool charging = (ps == SDL_POWERSTATE_CHARGING || ps == SDL_POWERSTATE_CHARGED ||
                     ps == SDL_POWERSTATE_NO_BATTERY);
    bool low = (ps == SDL_POWERSTATE_ON_BATTERY && pct >= 0 && pct < 20);

    lock_state();
    bool changed = (s_state.data.battery_pct != pct || s_state.data.battery_charging != charging ||
                    s_state.data.battery_low_warning != low);
    s_state.data.battery_pct = pct;
    s_state.data.battery_charging = charging;
    s_state.data.battery_low_warning = low;
    unlock_state();

    if (changed) {
        (void)nk_events_push(NK_EVENT_BATTERY_STATE, pct, low ? 1 : 0);
    }
}

void nk_app_state_set_battery_override(bool enabled, int pct, bool charging) {
    ensure_init();
    if (!enabled) {
        lock_state();
        bool was_overridden = s_state.data.battery_override;
        s_state.data.battery_override = false;
        unlock_state();
        nk_app_state_refresh_battery();
        if (was_overridden) {
            lock_state();
            int cur_pct = s_state.data.battery_pct;
            bool cur_low = s_state.data.battery_low_warning;
            unlock_state();
            (void)nk_events_push(NK_EVENT_BATTERY_STATE, cur_pct, cur_low ? 1 : 0);
        }
        return;
    }

    int clamped = pct;
    if (clamped < 0) {
        clamped = 0;
    }
    if (clamped > 100) {
        clamped = 100;
    }
    bool low = (!charging && clamped < 20);

    lock_state();
    s_state.data.battery_override = true;
    s_state.data.battery_pct = clamped;
    s_state.data.battery_charging = charging;
    s_state.data.battery_low_warning = low;
    unlock_state();

    (void)nk_events_push(NK_EVENT_BATTERY_STATE, clamped, low ? 1 : 0);
}

void nk_app_state_set_permissions(bool mic, bool notif, bool exact_alarm, bool fsi) {
    ensure_init();
    lock_state();
    s_state.data.perm_mic = mic;
    s_state.data.perm_notif = notif;
    s_state.data.perm_exact_alarm = exact_alarm;
    s_state.data.perm_fsi = fsi;
    unlock_state();
    int32_t mask = (mic ? 1 : 0) | (notif ? 2 : 0) | (exact_alarm ? 4 : 0) | (fsi ? 8 : 0);
    (void)nk_events_push(NK_EVENT_PERMISSION_STATE, mask, 0);
}

void nk_app_state_request_mic_permission(void) {
    ensure_init();
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.request_mic_permission != NULL) {
        ops.request_mic_permission(ops.userdata);
        return;
    }
    /* PC 版の代役：許可されたものとして反映（platform-boundary.md 2 章） */
    lock_state();
    s_state.data.perm_mic = true;
    if (s_state.data.debug_state == NK_UX7_PERM_MIC) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_PERMISSION_STATE, 1, 1);
}

void nk_app_state_request_notif_permission(void) {
    ensure_init();
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.request_notif_permission != NULL) {
        ops.request_notif_permission(ops.userdata);
        return;
    }
    lock_state();
    s_state.data.perm_notif = true;
    if (s_state.data.debug_state == NK_UX7_PERM_NOTIF) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_PERMISSION_STATE, 2, 1);
}

void nk_app_state_open_system_settings(const char *page_name) {
    ensure_init();
    SDL_Log("[Platform] OS設定を開く: %s", page_name != NULL ? page_name : "system");
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.open_system_settings != NULL) {
        ops.open_system_settings(page_name, ops.userdata);
        return;
    }
    /* PC 版の代役：設定から戻って許可が有効化された確認用 */
    lock_state();
    if (page_name != NULL && strcmp(page_name, "exact_alarm") == 0) {
        s_state.data.perm_exact_alarm = true;
        if (s_state.data.debug_state == NK_UX7_PERM_EXACT_ALARM) {
            s_state.data.debug_state = NK_UX7_NONE;
        }
    } else if (page_name != NULL && strcmp(page_name, "fsi") == 0) {
        s_state.data.perm_fsi = true;
        if (s_state.data.debug_state == NK_UX7_PERM_FSI) {
            s_state.data.debug_state = NK_UX7_NONE;
        }
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_PERMISSION_STATE, 4, 1);
}

void nk_app_state_apply_interruption_times(int64_t session_id, int64_t gap_start_ms,
                                           int64_t gap_end_ms) {
    ensure_init();
    char start_hm[16];
    char end_hm[16];
    format_hm_from_ms(gap_start_ms, start_hm, sizeof(start_hm));
    format_hm_from_ms(gap_end_ms, end_hm, sizeof(end_hm));
    char gap_buf[32];
    (void)snprintf(gap_buf, sizeof(gap_buf), "%s〜%s", start_hm, end_hm);

    lock_state();
    s_state.data.tracking = NK_TRACK_INTERRUPTED;
    s_state.data.interrupted_session_id = session_id;
    s_state.data.tracking_interrupted_sticky = true;
    copy_str(s_state.data.interrupted_gap_text, sizeof(s_state.data.interrupted_gap_text), gap_buf);
    unlock_state();

    (void)nk_events_push(NK_EVENT_TRACKING_STATE, (int32_t)NK_TRACK_INTERRUPTED,
                         (intptr_t)session_id);
}

bool nk_app_state_check_interrupted_db(nk_data *db) {
    ensure_init();
    if (db == NULL) {
        return false;
    }
    int64_t now_ms = nk_app_state_now_ms();
    nk_data_recovery_report report;
    memset(&report, 0, sizeof(report));
    nk_result rc = nk_data_recover_unfinished(db, now_ms, &report);
    if (rc != NK_OK || !report.has_interruption) {
        return false;
    }

    nk_app_state_apply_interruption_times(report.interrupted_session_id, report.gap_start_ms,
                                          report.gap_end_ms);
    return true;
}

void nk_app_state_start_tracking(void) {
    ensure_init();
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.start_tracking != NULL) {
        (void)ops.start_tracking(ops.userdata);
    }
    int64_t now = nk_app_state_now_ms();
    lock_state();
    s_state.data.tracking = NK_TRACK_RUNNING;
    s_state.data.tracking_start_ms = now;
    s_state.data.tracking_interrupted_sticky = false;
    if (s_state.data.debug_state == NK_UX7_TRACKING_INTERRUPTED) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_TRACKING_STATE, (int32_t)NK_TRACK_RUNNING, 0);
}

void nk_app_state_mark_tracking_interrupted(const char *gap_text) {
    ensure_init();
    lock_state();
    s_state.data.tracking = NK_TRACK_INTERRUPTED;
    s_state.data.tracking_interrupted_sticky = true;
    if (gap_text != NULL && gap_text[0] != '\0') {
        copy_str(s_state.data.interrupted_gap_text, sizeof(s_state.data.interrupted_gap_text),
                 gap_text);
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_TRACKING_STATE, (int32_t)NK_TRACK_INTERRUPTED, 1);
}

void nk_app_state_resume_tracking(void) {
    ensure_init();
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.start_tracking != NULL) {
        (void)ops.start_tracking(ops.userdata);
    }
    int64_t now = nk_app_state_now_ms();
    lock_state();
    s_state.data.tracking = NK_TRACK_RUNNING;
    if (s_state.data.tracking_start_ms <= 0) {
        s_state.data.tracking_start_ms = now;
    }
    s_state.data.tracking_interrupted_sticky = false;
    if (s_state.data.debug_state == NK_UX7_TRACKING_INTERRUPTED) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_TRACKING_STATE, (int32_t)NK_TRACK_RUNNING, 2);
}

void nk_app_state_stop_tracking(void) {
    ensure_init();
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.stop_tracking != NULL) {
        ops.stop_tracking(ops.userdata);
    }
    lock_state();
    s_state.data.tracking = NK_TRACK_IDLE;
    s_state.data.tracking_start_ms = 0;
    s_state.data.analysis_state = NK_ANALYSIS_RUN_SAVING;
    unlock_state();
    (void)nk_events_push(NK_EVENT_TRACKING_STATE, (int32_t)NK_TRACK_IDLE, 0);
    (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_SAVING, 0);
}

int32_t nk_app_state_tracking_elapsed_min(void) {
    ensure_init();
    lock_state();
    if (s_state.data.debug_state == NK_UX7_TRACKING ||
        s_state.data.debug_state == NK_UX7_TRACKING_INTERRUPTED) {
        int32_t base_min = 130; /* 2時間10分（UX-7 既定） */
        int32_t off_min = (int32_t)(s_state.data.time_offset_ms / INT64_C(60000));
        int32_t total = base_min + off_min;
        unlock_state();
        return total > 0 ? total : 0;
    }
    int64_t start = s_state.data.tracking_start_ms;
    int64_t now = wall_clock_ms() + s_state.data.time_offset_ms;
    unlock_state();
    if (start <= 0 || now <= start) {
        return 0;
    }
    return (int32_t)((now - start) / INT64_C(60000));
}

void nk_app_state_set_analysis_state(nk_analysis_run_state st) {
    ensure_init();
    lock_state();
    s_state.data.analysis_state = st;
    if (st == NK_ANALYSIS_RUN_FAILED) {
        s_state.data.analysis_failed_sticky = true;
    } else if (st == NK_ANALYSIS_RUN_OK) {
        s_state.data.analysis_failed_sticky = false;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)st, 0);
}

void nk_app_state_set_analysis_force_fail(bool force_fail) {
    ensure_init();
    lock_state();
    s_state.data.analysis_force_fail_next = force_fail;
    unlock_state();
}

static void execute_analysis_retry_body(void) {
    bool should_fail = false;
    lock_state();
    should_fail = s_state.data.analysis_force_fail_next;
    s_state.data.analysis_state = NK_ANALYSIS_RUN_ANALYZING;
    s_state.data.analysis_retry_count++;
    unlock_state();
    (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_ANALYZING, 0);

    if (should_fail) {
        lock_state();
        s_state.data.analysis_state = NK_ANALYSIS_RUN_FAILED;
        s_state.data.analysis_failed_sticky = true;
        s_state.analysis_worker_busy = false;
        unlock_state();
        (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_FAILED, 11);
        return;
    }

    lock_state();
    s_state.data.analysis_state = NK_ANALYSIS_RUN_OK;
    s_state.data.analysis_failed_sticky = false;
    if (s_state.data.debug_state == NK_UX7_ANALYSIS_FAILED) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    s_state.analysis_worker_busy = false;
    unlock_state();
    (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_OK, 0);
}

static int SDLCALL analysis_retry_worker(void *userdata) {
    (void)userdata;
    SDL_Delay(250);
    execute_analysis_retry_body();
    return 0;
}

void nk_app_state_retry_analysis_async(void) {
    ensure_init();
    nk_app_platform_ops ops;
    bool has_ops = false;
    lock_state();
    ops = s_state.platform_ops;
    has_ops = s_state.has_platform_ops;
    unlock_state();
    if (has_ops && ops.retry_analysis != NULL) {
        ops.retry_analysis(ops.userdata);
        return;
    }
    lock_state();
    if (s_state.analysis_worker_busy) {
        unlock_state();
        return;
    }
    s_state.analysis_worker_busy = true;
    s_state.data.analysis_state = NK_ANALYSIS_RUN_ANALYZING;
    if (s_state.data.debug_state == NK_UX7_ANALYSIS_FAILED) {
        s_state.data.debug_state = NK_UX7_ANALYZING;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_ANALYZING, 0);

    SDL_Thread *th = SDL_CreateThread(analysis_retry_worker, "nk-analysis-retry", NULL);
    if (th != NULL) {
        SDL_DetachThread(th);
    } else {
        execute_analysis_retry_body();
    }
}

void nk_app_state_retry_analysis_sync(void) {
    ensure_init();
    lock_state();
    s_state.analysis_worker_busy = true;
    unlock_state();
    execute_analysis_retry_body();
}

void nk_app_state_acknowledge_analysis_failure(void) {
    ensure_init();
    lock_state();
    s_state.data.analysis_failed_sticky = false;
    if (s_state.data.analysis_state == NK_ANALYSIS_RUN_FAILED) {
        s_state.data.analysis_state = NK_ANALYSIS_RUN_IDLE;
    }
    if (s_state.data.debug_state == NK_UX7_ANALYSIS_FAILED) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_IDLE, 0);
}

void nk_app_state_acknowledge_interruption(void) {
    ensure_init();
    lock_state();
    s_state.data.tracking_interrupted_sticky = false;
    if (s_state.data.tracking == NK_TRACK_INTERRUPTED) {
        s_state.data.tracking = NK_TRACK_IDLE;
    }
    if (s_state.data.debug_state == NK_UX7_TRACKING_INTERRUPTED) {
        s_state.data.debug_state = NK_UX7_NONE;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_TRACKING_STATE, (int32_t)NK_TRACK_IDLE, 0);
}

void nk_app_state_set_auto_paused(bool paused, const char *reason) {
    ensure_init();
    lock_state();
    s_state.data.auto_paused = paused;
    if (reason != NULL && reason[0] != '\0') {
        copy_str(s_state.data.auto_pause_reason, sizeof(s_state.data.auto_pause_reason), reason);
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_AUTOMODE_STATE, paused ? 1 : 0, 0);
}

/* UX-7 帯の優先順位（画面上部に 1 つだけ） */
nk_ux7_state_id nk_app_state_select_banner(nk_ui_screen screen) {
    ensure_init();
    nk_app_state_snapshot snap;
    nk_app_state_get(&snap);

    /* デバッグ上書きが帯の 8 状態のいずれかなら、該当画面でそのまま表示 */
    switch (snap.debug_state) {
    case NK_UX7_SAVING:
    case NK_UX7_ANALYZING:
        if (screen == NK_UI_HOME) {
            return snap.debug_state;
        }
        break;
    case NK_UX7_ANALYSIS_FAILED:
    case NK_UX7_FAILED:
    case NK_UX7_INSUFFICIENT:
        if (screen == NK_UI_HOME || screen == NK_UI_RECORD_DETAIL) {
            return snap.debug_state;
        }
        break;
    case NK_UX7_TRACKING_INTERRUPTED:
        if (screen == NK_UI_HOME || screen == NK_UI_TRACKING) {
            return NK_UX7_TRACKING_INTERRUPTED;
        }
        break;
    case NK_UX7_PERM_EXACT_ALARM:
        if (screen == NK_UI_ALARM_SETTINGS || screen == NK_UI_BEDROOM || screen == NK_UI_HOME) {
            return NK_UX7_PERM_EXACT_ALARM;
        }
        break;
    case NK_UX7_AUTO_PAUSED:
        if (screen == NK_UI_BEDROOM || screen == NK_UI_HOME) {
            return NK_UX7_AUTO_PAUSED;
        }
        break;
    default:
        break;
    }

    /* アラーム設定・寝室では許可の帯を最優先にする（UX-7 改訂版） */
    if (screen == NK_UI_ALARM_SETTINGS) {
        if (!snap.perm_exact_alarm) {
            return NK_UX7_PERM_EXACT_ALARM;
        }
        return NK_UX7_NONE;
    }
    if (screen == NK_UI_BEDROOM) {
        if (!snap.perm_exact_alarm) {
            return NK_UX7_PERM_EXACT_ALARM;
        }
        if (snap.auto_paused) {
            return NK_UX7_AUTO_PAUSED;
        }
        return NK_UX7_NONE;
    }
    if (screen == NK_UI_TRACKING) {
        if (snap.tracking_interrupted_sticky || snap.tracking == NK_TRACK_INTERRUPTED) {
            return NK_UX7_TRACKING_INTERRUPTED;
        }
        return NK_UX7_NONE;
    }
    if (screen == NK_UI_RECORD_DETAIL) {
        const nk_sleep_record *rec = nk_ui_store_selected();
        if (snap.analysis_failed_sticky || snap.analysis_state == NK_ANALYSIS_RUN_FAILED) {
            return NK_UX7_ANALYSIS_FAILED;
        }
        if (rec != NULL) {
            if (rec->quality == NK_QUALITY_FAILED) {
                return NK_UX7_FAILED;
            }
            if (rec->quality == NK_QUALITY_INSUFFICIENT) {
                return NK_UX7_INSUFFICIENT;
            }
        }
        return NK_UX7_NONE;
    }
    if (screen == NK_UI_HOME) {
        /* 優先順：計測中断 ＞ 分析失敗 ＞ 取得失敗 ＞ データ不足 ＞ 正確なアラーム許可 ＞
         * 自動一時停止 ＞ 保存中・分析中 */
        if (snap.tracking_interrupted_sticky || snap.tracking == NK_TRACK_INTERRUPTED) {
            return NK_UX7_TRACKING_INTERRUPTED;
        }
        if (snap.analysis_failed_sticky || snap.analysis_state == NK_ANALYSIS_RUN_FAILED) {
            return NK_UX7_ANALYSIS_FAILED;
        }
        const nk_sleep_record *latest = nk_ui_store_latest();
        if (latest != NULL && latest->quality == NK_QUALITY_FAILED) {
            return NK_UX7_FAILED;
        }
        if (latest != NULL && latest->quality == NK_QUALITY_INSUFFICIENT) {
            return NK_UX7_INSUFFICIENT;
        }
        if (!snap.perm_exact_alarm) {
            return NK_UX7_PERM_EXACT_ALARM;
        }
        if (snap.auto_paused) {
            return NK_UX7_AUTO_PAUSED;
        }
        if (snap.analysis_state == NK_ANALYSIS_RUN_SAVING) {
            return NK_UX7_SAVING;
        }
        if (snap.analysis_state == NK_ANALYSIS_RUN_ANALYZING) {
            return NK_UX7_ANALYZING;
        }
    }
    return NK_UX7_NONE;
}

void nk_app_state_set_debug_state(nk_ux7_state_id state) {
    ensure_init();
    lock_state();
    /* 状態切替時に前回のデバッグ上書きフラグが残留しないよう初期化する */
    s_state.data.analysis_state = NK_ANALYSIS_RUN_IDLE;
    s_state.data.analysis_failed_sticky = false;
    s_state.data.tracking = NK_TRACK_IDLE;
    s_state.data.tracking_interrupted_sticky = false;
    s_state.data.battery_override = false;
    s_state.data.perm_mic = true;
    s_state.data.perm_notif = true;
    s_state.data.perm_exact_alarm = true;
    s_state.data.perm_fsi = true;
    s_state.data.auto_paused = false;

    s_state.data.debug_state = state;
    if (state == NK_UX7_ANALYSIS_FAILED) {
        s_state.data.analysis_state = NK_ANALYSIS_RUN_FAILED;
        s_state.data.analysis_failed_sticky = true;
    } else if (state == NK_UX7_SAVING) {
        s_state.data.analysis_state = NK_ANALYSIS_RUN_SAVING;
    } else if (state == NK_UX7_ANALYZING) {
        s_state.data.analysis_state = NK_ANALYSIS_RUN_ANALYZING;
    } else if (state == NK_UX7_TRACKING) {
        s_state.data.tracking = NK_TRACK_RUNNING;
    } else if (state == NK_UX7_TRACKING_INTERRUPTED) {
        s_state.data.tracking = NK_TRACK_INTERRUPTED;
        s_state.data.tracking_interrupted_sticky = true;
    } else if (state == NK_UX7_AUTO_PAUSED) {
        s_state.data.auto_paused = true;
    }
    unlock_state();
    (void)nk_events_push(NK_EVENT_DEBUG_OVERRIDE, (int32_t)state, 0);
}

void nk_app_state_set_debug_ai2_reason(int q_num) {
    ensure_init();
    lock_state();
    s_state.data.debug_ai2_q = (q_num >= 0 && q_num <= 11) ? q_num : 0;
    unlock_state();
    (void)nk_events_push(NK_EVENT_DEBUG_OVERRIDE, q_num, 2);
}

void nk_app_state_set_debug_curtain_error(nk_curtain_api_error err) {
    ensure_init();
    lock_state();
    s_state.data.debug_curtain_err = err;
    unlock_state();
    (void)nk_events_push(NK_EVENT_DEBUG_OVERRIDE, (int32_t)err, 3);
}

nk_ux7_state_id nk_app_state_get_debug_state(void) {
    ensure_init();
    lock_state();
    nk_ux7_state_id st = s_state.data.debug_state;
    unlock_state();
    return st;
}

void nk_app_state_effective_curtain(nk_curtain_snapshot *out_snap) {
    ensure_init();
    if (out_snap == NULL) {
        return;
    }
    nk_curtain_get_snapshot(out_snap);

    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    switch (app.debug_state) {
    case NK_UX7_CURTAIN_CHECKING:
        out_snap->conn_state = NK_CURTAIN_CONN_CHECKING;
        out_snap->op_state = NK_CURTAIN_OP_IDLE;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        copy_str(out_snap->status_message, sizeof(out_snap->status_message),
                 "カーテンの状態を確かめています");
        break;
    case NK_UX7_CURTAIN_PENDING:
        out_snap->conn_state = NK_CURTAIN_CONN_CONNECTED;
        out_snap->op_state = NK_CURTAIN_OP_PENDING;
        out_snap->command_accepted = false;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        copy_str(out_snap->status_message, sizeof(out_snap->status_message),
                 "カーテンに伝えています");
        break;
    case NK_UX7_CURTAIN_OK:
        out_snap->conn_state = NK_CURTAIN_CONN_CONNECTED;
        out_snap->op_state = NK_CURTAIN_OP_CONFIRMED;
        out_snap->open_pct = 100;
        out_snap->failure_unseen = false;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        copy_str(out_snap->last_checked_time, sizeof(out_snap->last_checked_time), "6:20");
        copy_str(out_snap->status_message, sizeof(out_snap->status_message),
                 "開けました（6:20 確認）");
        break;
    case NK_UX7_CURTAIN_FAILED: {
        out_snap->conn_state = NK_CURTAIN_CONN_CONNECTED;
        out_snap->op_state = NK_CURTAIN_OP_FAILED;
        out_snap->last_api_error = app.debug_curtain_err;
        out_snap->failure_unseen = true;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        (void)snprintf(out_snap->status_message, sizeof(out_snap->status_message),
                       "開けられませんでした：%s",
                       nk_ux7_curtain_reason_text(app.debug_curtain_err));
        break;
    }
    case NK_UX7_CURTAIN_UNCONFIRMED:
        out_snap->conn_state = NK_CURTAIN_CONN_CONNECTED;
        out_snap->op_state = NK_CURTAIN_OP_UNCONFIRMED;
        out_snap->failure_unseen = true;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        copy_str(out_snap->status_message, sizeof(out_snap->status_message),
                 "命令は届きましたが、動いたか確認できませんでした");
        break;
    case NK_UX7_CURTAIN_OFFLINE:
        out_snap->conn_state = NK_CURTAIN_CONN_OFFLINE;
        out_snap->op_state = NK_CURTAIN_OP_IDLE;
        out_snap->last_api_error = NK_CURTAIN_API_ERR_NETWORK;
        out_snap->failure_unseen = true;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        copy_str(out_snap->status_message, sizeof(out_snap->status_message),
                 "カーテンにつながりません。ハブの電源とインターネット接続を確かめてください");
        break;
    case NK_UX7_CURTAIN_AUTH:
        out_snap->conn_state = NK_CURTAIN_CONN_DISCONNECTED;
        out_snap->op_state = NK_CURTAIN_OP_FAILED;
        out_snap->last_api_error = NK_CURTAIN_API_ERR_AUTH;
        out_snap->failure_unseen = true;
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        copy_str(out_snap->masked_secret, sizeof(out_snap->masked_secret), "…9f0c");
        copy_str(out_snap->status_message, sizeof(out_snap->status_message),
                 "トークンかシークレットが違うか、端末の時刻がずれています");
        break;
    case NK_UX7_AUTO_PAUSED:
        out_snap->conn_state = NK_CURTAIN_CONN_OFFLINE;
        copy_str(out_snap->device_name, sizeof(out_snap->device_name), "寝室カーテン");
        copy_str(out_snap->masked_token, sizeof(out_snap->masked_token), "…a1b2");
        break;
    default:
        break;
    }
}

bool nk_app_state_has_unacknowledged_failure(void) {
    ensure_init();
    nk_app_state_snapshot app;
    nk_app_state_get(&app);
    if (app.analysis_failed_sticky || app.tracking_interrupted_sticky || app.auto_paused) {
        return true;
    }
    nk_curtain_snapshot csnap;
    nk_app_state_effective_curtain(&csnap);
    if (csnap.op_state == NK_CURTAIN_OP_FAILED || csnap.op_state == NK_CURTAIN_OP_UNCONFIRMED ||
        csnap.failure_unseen) {
        return true;
    }
    return false;
}
