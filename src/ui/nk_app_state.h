/*
 * 例外状態・計測中断と再開・電池残量・分析再実行・PC デバッグ設定・時刻早送りの管理
 */
#ifndef NK_APP_STATE_H
#define NK_APP_STATE_H

#include "curtain.h"
#include "data.h"
#include "nk_ux7.h"
#include "ui.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum nk_tracking_status {
    NK_TRACK_IDLE = 0,
    NK_TRACK_RUNNING,
    NK_TRACK_INTERRUPTED,
    NK_TRACK_SAVING
} nk_tracking_status;

typedef enum nk_analysis_run_state {
    NK_ANALYSIS_RUN_IDLE = 0,
    NK_ANALYSIS_RUN_SAVING,
    NK_ANALYSIS_RUN_ANALYZING,
    NK_ANALYSIS_RUN_FAILED, /* Q11：ユーザーが見て再実行するまで残す */
    NK_ANALYSIS_RUN_OK
} nk_analysis_run_state;

typedef struct nk_app_state_snapshot {
    /* 仮想時計（ADR-0011 時刻の早送り） */
    int64_t time_offset_ms;
    int64_t now_ms;

    /* 計測・中断検出・再開 */
    nk_tracking_status tracking;
    int64_t tracking_start_ms;
    int64_t interrupted_session_id;
    char interrupted_gap_text[32]; /* 例: "3:10〜4:40" */
    bool tracking_interrupted_sticky;

    /* 保存・分析・分析再実行 */
    nk_analysis_run_state analysis_state;
    bool analysis_failed_sticky;
    uint32_t analysis_retry_count;
    bool analysis_force_fail_next; /* テスト・デバッグ用：次の再実行を失敗させる */

    /* 電池残量（SDL_GetPowerInfo またはデバッグ上書き） */
    int battery_pct; /* -1 = 不明 */
    bool battery_charging;
    bool battery_low_warning; /* 充電しておらず 20% 未満のとき true */
    bool battery_override;

    /* 権限（PC 版は既定で許可、デバッグ設定で切替可） */
    bool perm_mic;
    bool perm_notif;
    bool perm_exact_alarm;
    bool perm_fsi;

    /* 自動モード一時停止（ST-AUTO-PAUSED） */
    bool auto_paused;
    char auto_pause_reason[96];

    /* 記録欠損・不足の補助（ST-FAILED / ST-INSUFFICIENT / ST-PARTIAL-GAP） */
    unsigned int active_reason_bits;

    /* PC デバッグ状態上書き（ADR-0011） */
    nk_ux7_state_id debug_state;
    int debug_ai2_q; /* 0 = 状態の既定、1〜11 = 明示指定 */
    nk_curtain_api_error debug_curtain_err;
} nk_app_state_snapshot;

/* プラットフォーム層フック（Android 等で OS 権限・設定・夜間計測・分析を接続する） */
typedef struct nk_app_platform_ops {
    void *userdata;
    void (*request_mic_permission)(void *userdata);
    void (*request_notif_permission)(void *userdata);
    void (*open_system_settings)(const char *page_name, void *userdata);
    bool (*start_tracking)(void *userdata);
    void (*stop_tracking)(void *userdata);
    void (*retry_analysis)(void *userdata);
} nk_app_platform_ops;

void nk_app_state_set_platform_ops(const nk_app_platform_ops *ops);

/* 初期化・リセット */
void nk_app_state_init(void);
void nk_app_state_deinit(void);
void nk_app_state_get(nk_app_state_snapshot *out_snap);

/* 仮想時計・時刻の早送り（ADR-0011） */
int64_t nk_app_state_now_ms(void);
void nk_app_state_fast_forward_ms(int64_t delta_ms);
void nk_app_state_reset_clock(void);
void nk_app_state_format_clock(int64_t utc_ms, char *out_buf, size_t buf_size);

/* 電池残量の取得・更新（SDL_GetPowerInfo）とデバッグ上書き */
void nk_app_state_refresh_battery(void);
void nk_app_state_set_battery_override(bool enabled, int pct, bool charging);

/* 権限状態の更新（SDL_PushEvent で通知） */
void nk_app_state_set_permissions(bool mic, bool notif, bool exact_alarm, bool fsi);
void nk_app_state_request_mic_permission(void);
void nk_app_state_request_notif_permission(void);
void nk_app_state_open_system_settings(const char *page_name);

/* 計測の開始・中断検出（DB 復旧）・再開・終了 */
bool nk_app_state_check_interrupted_db(nk_data *db);
void nk_app_state_apply_interruption_times(int64_t session_id, int64_t gap_start_ms,
                                           int64_t gap_end_ms);
void nk_app_state_start_tracking(void);
void nk_app_state_mark_tracking_interrupted(const char *gap_text);
void nk_app_state_resume_tracking(void);
void nk_app_state_stop_tracking(void);
int32_t nk_app_state_tracking_elapsed_min(void);

/* 分析状態の更新・再実行（ワーカースレッド → SDL_PushEvent） */
void nk_app_state_set_analysis_state(nk_analysis_run_state st);
void nk_app_state_set_analysis_force_fail(bool force_fail);
void nk_app_state_retry_analysis_async(void);
void nk_app_state_retry_analysis_sync(void);
void nk_app_state_acknowledge_analysis_failure(void);
void nk_app_state_acknowledge_interruption(void);

/* 自動モード一時停止の更新 */
void nk_app_state_set_auto_paused(bool paused, const char *reason);

/* 画面ごとの最優先バナーを 1 つ選ぶ（UX-7：画面上部に 1 つだけ） */
nk_ux7_state_id nk_app_state_select_banner(nk_ui_screen screen);

/* PC デバッグ状態切替（ADR-0011：UX-7 の全 24 状態を表示） */
void nk_app_state_set_debug_state(nk_ux7_state_id state);
void nk_app_state_set_debug_ai2_reason(int q_num);
void nk_app_state_set_debug_curtain_error(nk_curtain_api_error err);
nk_ux7_state_id nk_app_state_get_debug_state(void);

/* デバッグ上書きを反映したカーテン状態スナップショットを返す */
void nk_app_state_effective_curtain(nk_curtain_snapshot *out_snap);

/* テスト・外部連携用：失敗表示が画面に残っているかを確認 */
bool nk_app_state_has_unacknowledged_failure(void);

#endif /* NK_APP_STATE_H */
