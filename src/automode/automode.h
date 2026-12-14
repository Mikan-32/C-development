#ifndef NK_AUTOMODE_H
#define NK_AUTOMODE_H

#include "result.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NK_AUTOMODE_MAX_LOGS         5
#define NK_AUTOMODE_LEAD_MIN_MIN     5
#define NK_AUTOMODE_LEAD_MIN_MAX     30
#define NK_AUTOMODE_LEAD_MIN_DEFAULT 10
#define NK_AUTOMODE_RETRY1_DELAY_MS  15000
#define NK_AUTOMODE_RETRY2_DELAY_MS  60000

/* プラットフォーム予約 ID（Android Scheduler.kt / NativeBridge と整合） */
#define NK_AUTOMODE_SCHED_ID_ALARM        201
#define NK_AUTOMODE_SCHED_ID_CURTAIN_OPEN 202
#define NK_AUTOMODE_NOTICE_ID_RESULT      301
#define NK_AUTOMODE_NOTICE_ID_PAUSED      302

/* NativeBridge.kt の定数と同一値 */
#define NK_AUTOMODE_ACT_SNOOZE        0
#define NK_AUTOMODE_ACT_STOP_ALARM    1
#define NK_AUTOMODE_ACT_STOP_TRACKING 2
#define NK_AUTOMODE_ACT_SKIP          3
#define NK_AUTOMODE_ACT_OFF           4

#define NK_AUTOMODE_NOTICE_INFO     0
#define NK_AUTOMODE_NOTICE_AUTOMODE 1
#define NK_AUTOMODE_NOTICE_REMINDER 2

typedef enum nk_automode_state {
    NK_AUTOMODE_OFF = 0,    /* オフ（初期値） */
    NK_AUTOMODE_ACTIVE = 1, /* オン（動作中） */
    NK_AUTOMODE_PAUSED = 2  /* 一時停止中（勝手にオフにしない） */
} nk_automode_state;

typedef enum nk_automode_pause_reason {
    NK_AUTOMODE_PAUSE_NONE = 0,
    NK_AUTOMODE_PAUSE_NO_EXACT_ALARM,       /* 正確なアラームの許可がない */
    NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED, /* カーテンが未接続 */
    NK_AUTOMODE_PAUSE_CURTAIN_OFFLINE,      /* カーテンにつながりません */
    NK_AUTOMODE_PAUSE_CURTAIN_AUTH          /* 認証エラー */
} nk_automode_pause_reason;

typedef enum nk_automode_curtain_conn {
    NK_AUTOMODE_CONN_DISCONNECTED = 0,
    NK_AUTOMODE_CONN_CONNECTED,
    NK_AUTOMODE_CONN_OFFLINE
} nk_automode_curtain_conn;

typedef enum nk_automode_exec_result {
    NK_AUTOMODE_EXEC_CONFIRMED = 0,  /* 成功（確認済み） */
    NK_AUTOMODE_EXEC_UNCONFIRMED,    /* 未確認（命令は届いたが確認できず） */
    NK_AUTOMODE_EXEC_FAILED_NETWORK, /* 通信失敗 */
    NK_AUTOMODE_EXEC_FAILED_AUTH,    /* 認証失敗 */
    NK_AUTOMODE_EXEC_FAILED_DEVICE,  /* 機器・ハブ未応答 */
    NK_AUTOMODE_EXEC_FAILED_DISCONN, /* 未接続 */
    NK_AUTOMODE_EXEC_FAILED_RATE,    /* 回数上限 */
    NK_AUTOMODE_EXEC_CANCELLED       /* 手動操作・停止による取り消し */
} nk_automode_exec_result;

typedef enum nk_automode_action_kind {
    NK_AUTOMODE_ACTION_NONE = 0,
    NK_AUTOMODE_ACTION_ALARM_SET,           /* 動作 1: アラームをセット */
    NK_AUTOMODE_ACTION_CURTAIN_OPEN_QUIET,  /* 動作 2: アラーム N 分前に静音で開ける */
    NK_AUTOMODE_ACTION_CURTAIN_CLOSE_SLEEP, /* 動作 3: 「おやすみ」で閉める */
    NK_AUTOMODE_ACTION_CURTAIN_OPEN_WAKE,   /* 動作 4: アラーム前「起きた」で開ける */
    NK_AUTOMODE_ACTION_SKIPPED,             /* スキップした */
    NK_AUTOMODE_ACTION_SUPPRESSED_MANUAL,   /* 手動で閉めたため今朝は開け直さない */
    NK_AUTOMODE_ACTION_MANUAL_OVERRIDE,     /* 手動優先で自動動作を取り消した */
    NK_AUTOMODE_ACTION_PAUSED,              /* 一時停止した */
    NK_AUTOMODE_ACTION_STOPPED              /* 自動モードを止めた */
} nk_automode_action_kind;

typedef struct nk_automode_local_time {
    int year; /* 西暦（例: 2026） */
    int mon;  /* 1..12 */
    int mday; /* 1..31 */
    int wday; /* 0=日, 1=月, ..., 6=土 */
    int hour; /* 0..23 */
    int min;  /* 0..59 */
    int sec;  /* 0..59 */
} nk_automode_local_time;

/* 自動モードの設定（平日・休日アラーム時刻、開ける時刻の前倒し分） */
typedef struct nk_automode_config {
    bool weekday_alarm_enabled;
    int weekday_alarm_hour; /* 既定 6 */
    int weekday_alarm_min;  /* 既定 30 */

    bool weekend_alarm_enabled;
    int weekend_alarm_hour; /* 既定 8 */
    int weekend_alarm_min;  /* 既定 0 */

    int open_lead_min; /* 5〜30 分（既定 10） */
} nk_automode_config;

typedef struct nk_automode_log_entry {
    int64_t timestamp_ms;
    char when_text[24];
    char message[128];
    nk_automode_action_kind kind;
    bool is_error;
    bool confirmed;
} nk_automode_log_entry;

/* 次回自動動作の予定（BR-01 カード表示・スケジュール登録の単一情報源） */
typedef struct nk_automode_next_plan {
    bool has_alarm;
    int64_t alarm_ms;
    nk_automode_local_time alarm_local;

    bool has_curtain_open;
    int64_t curtain_open_ms;
    nk_automode_local_time curtain_open_local;
    bool curtain_open_skipped;    /* 次の 1 回だけスキップ対象か */
    bool curtain_open_suppressed; /* 今朝手動で閉めたため抑止中か */

    char summary[128];
} nk_automode_next_plan;

/* BR-03 の 4 項目を実際の時刻で整形した表示文 */
typedef struct nk_automode_explanation {
    char item1[128];
    char item2[128];
    char item3[128];
    char item4[128];
    char notice[192];
} nk_automode_explanation;

typedef struct nk_automode_snapshot {
    bool enabled; /* ユーザーがオンにしているか（PAUSED でも true、初期値 false） */
    nk_automode_state state;
    nk_automode_pause_reason pause_reason;
    char pause_reason_text[128];
    char pause_fix_text[128];

    nk_automode_config config;

    bool skip_next_open;
    int skip_target_day;      /* YYYYMMDD（0=なし） */
    int last_auto_opened_day; /* YYYYMMDD（0=なし） */
    int suppressed_open_day;  /* YYYYMMDD（0=なし） */

    bool curtain_task_running;
    nk_automode_exec_result last_curtain_result;
    char last_curtain_message[128];

    nk_automode_next_plan next_plan;
    nk_automode_log_entry logs[NK_AUTOMODE_MAX_LOGS];
    int log_count;
} nk_automode_snapshot;

/* 時刻・待機・カーテン操作・OS 予約・通知を差し替えるフック（NULL の項目は既定実装を使用） */
typedef struct nk_automode_ops {
    int64_t (*now_ms)(void *userdata);
    bool (*to_local)(int64_t epoch_ms, nk_automode_local_time *out_local, void *userdata);
    int64_t (*from_local)(const nk_automode_local_time *local, void *userdata);
    bool (*wait_ms)(int delay_ms, void *userdata);

    nk_automode_curtain_conn (*get_curtain_conn)(void *userdata);
    nk_automode_exec_result (*curtain_open_quiet)(void *userdata);
    nk_automode_exec_result (*curtain_close)(void *userdata);

    bool (*can_schedule_exact_alarm)(void *userdata);
    bool (*open_exact_alarm_settings)(void *userdata);

    bool (*schedule_alarm)(int schedule_id, int64_t at_ms, const char *title, const char *body,
                           void *userdata);
    bool (*schedule_curtain_open)(int schedule_id, int64_t at_ms, const char *title,
                                  const char *body, void *userdata);
    void (*cancel_schedule)(int schedule_id, void *userdata);
    void (*post_notice)(int kind, int notice_id, const char *title, const char *body,
                        void *userdata);

    void *userdata;
} nk_automode_ops;

/* 初期化・終了（初期値はオフ。DB が開いていれば保存済みの状態と記録を復元する） */
nk_result nk_automode_init(void);
void nk_automode_deinit(void);

/* プラットフォーム・単体テスト向けの依存差し替え */
void nk_automode_set_ops(const nk_automode_ops *ops);
void nk_automode_set_retry_delays_ms(int retry1_ms, int retry2_ms);

/* 既定設定の取得・設定変更・BR-03 説明文の生成 */
void nk_automode_default_config(nk_automode_config *out_cfg);
nk_result nk_automode_set_config(const nk_automode_config *cfg);
void nk_automode_format_explanation(const nk_automode_config *cfg,
                                    nk_automode_explanation *out_expl);

/* スナップショット取得・次回予定計算・前提条件確認 */
void nk_automode_get_snapshot(nk_automode_snapshot *out_snap);
void nk_automode_compute_next_plan(nk_automode_next_plan *out_plan);
bool nk_automode_check_prerequisites(nk_automode_pause_reason *out_missing);
bool nk_automode_open_exact_alarm_settings(void);

/* 有効化・手動停止・一時停止／自動復帰の再評価 */
nk_result nk_automode_enable(void);
nk_result nk_automode_disable(void);
nk_result nk_automode_refresh_readiness(void);

/* 次の 1 回だけスキップ・取り消し */
nk_result nk_automode_skip_next_open(void);
nk_result nk_automode_cancel_skip(void);

/* ADR-0009 の 4 動作のトリガー（同期版：テスト・ヘッドレス用） */
nk_result nk_automode_on_scheduled_alarm(void);
nk_result nk_automode_on_scheduled_curtain_open(void);
nk_result nk_automode_on_sleep_start(void);
nk_result nk_automode_on_wake_up(void);

/* UI スレッドから非同期実行するラッパー */
nk_result nk_automode_on_sleep_start_async(void);
nk_result nk_automode_on_wake_up_async(void);
nk_result nk_automode_run_scheduled_open_async(void);

/* 手動優先：実行中の自動動作（再試行を含む）を取り消し、自動開け後の手動閉めならその朝は抑止 */
void nk_automode_on_manual_curtain_action(bool is_close_action, int target_open_pct);

/* 通知のボタン（「次の 1 回だけスキップ」「自動モードを止める」）の入口（ヘッドレス対応） */
nk_result nk_automode_handle_notification_action(int action, int id);
void nk_on_notification_action(int action, int id);

#endif /* NK_AUTOMODE_H */
