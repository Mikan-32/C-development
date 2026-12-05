#include "automode.h"

#include "curtain.h"
#include "nk_db.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    SDL_Mutex *lock;
    SDL_Condition *cancel_cond;
    SDL_Condition *worker_done_cond;
    int active_workers;

    bool enabled;
    nk_automode_state state;
    nk_automode_pause_reason pause_reason;
    bool pause_notified;

    nk_automode_config config;

    bool skip_next_open;
    int skip_target_day;
    int last_auto_opened_day;
    int suppressed_open_day;
    int attempting_open_day;

    bool curtain_task_running;
    uint32_t cancel_gen;
    nk_automode_exec_result last_curtain_result;
    char last_curtain_message[128];

    int retry1_delay_ms;
    int retry2_delay_ms;

    nk_automode_log_entry logs[NK_AUTOMODE_MAX_LOGS];
    int log_count;

    nk_automode_ops ops;
    bool has_custom_ops;
} automode_ctx;

typedef enum {
    WORKER_JOB_SLEEP_START = 0,
    WORKER_JOB_WAKE_UP,
    WORKER_JOB_SCHEDULED_OPEN
} worker_job_kind;

static automode_ctx s_ctx;
static bool s_initialized = false;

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

static bool is_leap_year(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int days_in_month(int year, int mon) {
    static const int k_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (mon < 1 || mon > 12) {
        return 30;
    }
    if (mon == 2 && is_leap_year(year)) {
        return 29;
    }
    return k_days[mon - 1];
}

/* Sakamoto's algorithm: 0=日, 1=月, ..., 6=土 */
static int calc_wday(int y, int m, int d) {
    static const int k_t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) {
        y -= 1;
    }
    return (y + y / 4 - y / 100 + y / 400 + k_t[m - 1] + d) % 7;
}

static int make_day_key(int year, int mon, int mday) {
    return year * 10000 + mon * 100 + mday;
}

static void advance_ymd(int year, int mon, int mday, int delta_days, int *out_y, int *out_m,
                        int *out_d) {
    int y = year;
    int m = mon;
    int d = mday + delta_days;
    while (d > days_in_month(y, m)) {
        d -= days_in_month(y, m);
        m++;
        if (m > 12) {
            m = 1;
            y++;
        }
    }
    while (d < 1) {
        m--;
        if (m < 1) {
            m = 12;
            y--;
        }
        d += days_in_month(y, m);
    }
    *out_y = y;
    *out_m = m;
    *out_d = d;
}

static bool is_weekday_num(int wday) {
    return wday >= 1 && wday <= 5;
}

static const char *wday_jp(int wday) {
    static const char *const k_names[7] = {"日", "月", "火", "水", "木", "金", "土"};
    if (wday < 0 || wday > 6) {
        return "日";
    }
    return k_names[wday];
}

static void subtract_minutes_hhmm(int hour, int min, int sub_min, int *out_h, int *out_m) {
    int total = (hour * 60 + min - sub_min) % 1440;
    if (total < 0) {
        total += 1440;
    }
    *out_h = total / 60;
    *out_m = total % 60;
}

/* ---------------------------------------------------------------- 時刻・プラットフォーム既定実装
 */

static int64_t default_now_ms(void) {
    return (int64_t)time(NULL) * 1000LL;
}

static bool default_to_local(int64_t epoch_ms, nk_automode_local_time *out_local) {
    time_t sec = (time_t)(epoch_ms / 1000LL);
    struct tm tm_val;
    memset(&tm_val, 0, sizeof(tm_val));
#if defined(_WIN32)
    if (localtime_s(&tm_val, &sec) != 0) {
        return false;
    }
#else
    const struct tm *ptm = localtime(&sec);
    if (ptm == NULL) {
        return false;
    }
    tm_val = *ptm;
#endif
    out_local->year = tm_val.tm_year + 1900;
    out_local->mon = tm_val.tm_mon + 1;
    out_local->mday = tm_val.tm_mday;
    out_local->wday = tm_val.tm_wday;
    out_local->hour = tm_val.tm_hour;
    out_local->min = tm_val.tm_min;
    out_local->sec = tm_val.tm_sec;
    return true;
}

static int64_t default_from_local(const nk_automode_local_time *local) {
    struct tm tm_val;
    memset(&tm_val, 0, sizeof(tm_val));
    tm_val.tm_year = local->year - 1900;
    tm_val.tm_mon = local->mon - 1;
    tm_val.tm_mday = local->mday;
    tm_val.tm_hour = local->hour;
    tm_val.tm_min = local->min;
    tm_val.tm_sec = local->sec;
    tm_val.tm_isdst = -1;
    time_t t = mktime(&tm_val);
    return (int64_t)t * 1000LL;
}

static nk_automode_ops snapshot_ops(void) {
    nk_automode_ops ops;
    memset(&ops, 0, sizeof(ops));
    if (!s_initialized || s_ctx.lock == NULL) {
        return ops;
    }
    SDL_LockMutex(s_ctx.lock);
    ops = s_ctx.ops;
    SDL_UnlockMutex(s_ctx.lock);
    return ops;
}

static int64_t call_now_ms(const nk_automode_ops *ops) {
    if (ops != NULL && ops->now_ms != NULL) {
        return ops->now_ms(ops->userdata);
    }
    return default_now_ms();
}

static bool call_to_local(const nk_automode_ops *ops, int64_t epoch_ms,
                          nk_automode_local_time *out_local) {
    if (ops != NULL && ops->to_local != NULL) {
        return ops->to_local(epoch_ms, out_local, ops->userdata);
    }
    return default_to_local(epoch_ms, out_local);
}

static int64_t call_from_local(const nk_automode_ops *ops, const nk_automode_local_time *local) {
    if (ops != NULL && ops->from_local != NULL) {
        return ops->from_local(local, ops->userdata);
    }
    return default_from_local(local);
}

static nk_automode_curtain_conn call_get_curtain_conn(const nk_automode_ops *ops) {
    if (ops != NULL && ops->get_curtain_conn != NULL) {
        return ops->get_curtain_conn(ops->userdata);
    }
    nk_curtain_snapshot csnap;
    nk_curtain_get_snapshot(&csnap);
    if (csnap.conn_state == NK_CURTAIN_CONN_CONNECTED) {
        return NK_AUTOMODE_CONN_CONNECTED;
    }
    if (csnap.conn_state == NK_CURTAIN_CONN_OFFLINE) {
        return NK_AUTOMODE_CONN_OFFLINE;
    }
    return NK_AUTOMODE_CONN_DISCONNECTED;
}

static bool call_can_schedule_exact_alarm(const nk_automode_ops *ops) {
    if (ops != NULL && ops->can_schedule_exact_alarm != NULL) {
        return ops->can_schedule_exact_alarm(ops->userdata);
    }
    /* PC 版代役は「すべて可」（platform-boundary.md 2 章） */
    return true;
}

static nk_automode_exec_result map_curtain_exec_result(nk_result rc, nk_curtain_op_state op_st,
                                                       nk_curtain_api_error api_err) {
    if (rc == NK_ERROR_NOT_RUNNING) {
        return NK_AUTOMODE_EXEC_CANCELLED;
    }
    if (rc == NK_OK && op_st == NK_CURTAIN_OP_CONFIRMED) {
        return NK_AUTOMODE_EXEC_CONFIRMED;
    }
    if (op_st == NK_CURTAIN_OP_UNCONFIRMED) {
        return NK_AUTOMODE_EXEC_UNCONFIRMED;
    }
    if (rc == NK_ERROR_PERMISSION_REQUIRED && api_err == NK_CURTAIN_API_ERR_AUTH) {
        nk_curtain_snapshot csnap;
        nk_curtain_get_snapshot(&csnap);
        if (csnap.device_id[0] == '\0') {
            return NK_AUTOMODE_EXEC_FAILED_DISCONN;
        }
        return NK_AUTOMODE_EXEC_FAILED_AUTH;
    }
    switch (api_err) {
    case NK_CURTAIN_API_ERR_AUTH:
        return NK_AUTOMODE_EXEC_FAILED_AUTH;
    case NK_CURTAIN_API_ERR_NETWORK:
        return NK_AUTOMODE_EXEC_FAILED_NETWORK;
    case NK_CURTAIN_API_ERR_RATE_LIMIT:
        return NK_AUTOMODE_EXEC_FAILED_RATE;
    case NK_CURTAIN_API_ERR_DEVICE:
    case NK_CURTAIN_API_ERR_PARSE:
    default:
        return NK_AUTOMODE_EXEC_FAILED_DEVICE;
    }
}

static nk_automode_exec_result call_curtain_open_quiet(const nk_automode_ops *ops,
                                                       const char *log_prefix) {
    if (ops != NULL && ops->curtain_open_quiet != NULL) {
        return ops->curtain_open_quiet(ops->userdata);
    }
    nk_curtain_op_state op_st = NK_CURTAIN_OP_IDLE;
    nk_curtain_api_error api_err = NK_CURTAIN_API_ERR_NONE;
    nk_result rc = nk_curtain_open_quiet_once(log_prefix, &op_st, &api_err);
    return map_curtain_exec_result(rc, op_st, api_err);
}

static nk_automode_exec_result call_curtain_close(const nk_automode_ops *ops,
                                                  const char *log_prefix) {
    if (ops != NULL && ops->curtain_close != NULL) {
        return ops->curtain_close(ops->userdata);
    }
    nk_curtain_op_state op_st = NK_CURTAIN_OP_IDLE;
    nk_curtain_api_error api_err = NK_CURTAIN_API_ERR_NONE;
    nk_result rc = nk_curtain_close_auto_once(log_prefix, &op_st, &api_err);
    return map_curtain_exec_result(rc, op_st, api_err);
}

static void call_post_notice(const nk_automode_ops *ops, int kind, int notice_id, const char *title,
                             const char *body) {
    if (ops != NULL && ops->post_notice != NULL) {
        ops->post_notice(kind, notice_id, title, body, ops->userdata);
        return;
    }
    SDL_Log("[AutoMode Notice kind=%d id=%d] %s: %s", kind, notice_id, title, body);
}

/* ---------------------------------------------------------------- 文言ヘルパー */

static void pause_reason_texts(nk_automode_pause_reason reason, char *out_reason, size_t r_sz,
                               char *out_fix, size_t f_sz) {
    switch (reason) {
    case NK_AUTOMODE_PAUSE_NO_EXACT_ALARM:
        copy_str(out_reason, r_sz, "正確な時刻に鳴らすための許可がオフです");
        copy_str(out_fix, f_sz,
                 "端末の設定で「アラームとリマインダー」を許可すると自動で再開します");
        break;
    case NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED:
        copy_str(out_reason, r_sz, "カーテンが未接続です");
        copy_str(out_fix, f_sz, "「カーテンをつなぐ」で接続すると自動で再開します");
        break;
    case NK_AUTOMODE_PAUSE_CURTAIN_AUTH:
        copy_str(out_reason, r_sz, "カーテンの認証に失敗しました");
        copy_str(out_fix, f_sz,
                 "「カーテンをつなぐ」でトークンとシークレットを貼り付け直すと再開します");
        break;
    case NK_AUTOMODE_PAUSE_CURTAIN_OFFLINE:
        copy_str(out_reason, r_sz, "カーテンにつながりません");
        copy_str(out_fix, f_sz, "ハブの電源とインターネット接続を確かめると再開します");
        break;
    case NK_AUTOMODE_PAUSE_NONE:
    default:
        copy_str(out_reason, r_sz, "");
        copy_str(out_fix, f_sz, "");
        break;
    }
}

static const char *exec_failure_reason_text(nk_automode_exec_result res) {
    switch (res) {
    case NK_AUTOMODE_EXEC_FAILED_NETWORK:
        return "インターネットにつながりません";
    case NK_AUTOMODE_EXEC_FAILED_AUTH:
        return "接続の設定を確かめてください（トークン・シークレット・端末の時刻）";
    case NK_AUTOMODE_EXEC_FAILED_DISCONN:
        return "カーテンが未接続です";
    case NK_AUTOMODE_EXEC_FAILED_RATE:
        return "今日の操作回数の上限に達しました";
    case NK_AUTOMODE_EXEC_FAILED_DEVICE:
    default:
        return "カーテンが応答しません（ハブがオフラインの可能性があります）";
    }
}

static void format_when_relative(const nk_automode_local_time *now_lt,
                                 const nk_automode_local_time *ev_lt, char *out_buf,
                                 size_t out_sz) {
    int today_key = make_day_key(now_lt->year, now_lt->mon, now_lt->mday);
    int yest_y = 0, yest_m = 0, yest_d = 0;
    advance_ymd(now_lt->year, now_lt->mon, now_lt->mday, -1, &yest_y, &yest_m, &yest_d);
    int yest_key = make_day_key(yest_y, yest_m, yest_d);
    int ev_key = make_day_key(ev_lt->year, ev_lt->mon, ev_lt->mday);

    if (ev_key == today_key) {
        if (ev_lt->hour < 12) {
            (void)snprintf(out_buf, out_sz, "今朝 %d:%02d", ev_lt->hour, ev_lt->min);
        } else if (ev_lt->hour < 18) {
            (void)snprintf(out_buf, out_sz, "今日 %d:%02d", ev_lt->hour, ev_lt->min);
        } else {
            (void)snprintf(out_buf, out_sz, "今夜 %d:%02d", ev_lt->hour, ev_lt->min);
        }
    } else if (ev_key == yest_key) {
        if (ev_lt->hour >= 18) {
            (void)snprintf(out_buf, out_sz, "昨夜 %d:%02d", ev_lt->hour, ev_lt->min);
        } else {
            (void)snprintf(out_buf, out_sz, "昨日 %d:%02d", ev_lt->hour, ev_lt->min);
        }
    } else {
        (void)snprintf(out_buf, out_sz, "%d/%d %d:%02d", ev_lt->mon, ev_lt->mday, ev_lt->hour,
                       ev_lt->min);
    }
}

/* ---------------------------------------------------------------- DB 永続化 */

static void ensure_db_tables(void) {
    sqlite3 *db = nk_db_get_handle();
    if (db == NULL) {
        return;
    }
    const char *sql_cfg = "CREATE TABLE IF NOT EXISTS automode_config ("
                          "    id INTEGER PRIMARY KEY CHECK (id = 1),"
                          "    enabled INTEGER NOT NULL,"
                          "    state INTEGER NOT NULL,"
                          "    pause_reason INTEGER NOT NULL,"
                          "    weekday_alarm_enabled INTEGER NOT NULL,"
                          "    weekday_alarm_hour INTEGER NOT NULL,"
                          "    weekday_alarm_min INTEGER NOT NULL,"
                          "    weekend_alarm_enabled INTEGER NOT NULL,"
                          "    weekend_alarm_hour INTEGER NOT NULL,"
                          "    weekend_alarm_min INTEGER NOT NULL,"
                          "    open_lead_min INTEGER NOT NULL,"
                          "    skip_next_open INTEGER NOT NULL,"
                          "    skip_target_day INTEGER NOT NULL,"
                          "    last_auto_opened_day INTEGER NOT NULL,"
                          "    suppressed_open_day INTEGER NOT NULL,"
                          "    pause_notified INTEGER NOT NULL"
                          ");";
    const char *sql_logs = "CREATE TABLE IF NOT EXISTS automode_logs ("
                           "    id INTEGER PRIMARY KEY AUTOINCREMENT,"
                           "    timestamp_ms INTEGER NOT NULL,"
                           "    when_text TEXT NOT NULL,"
                           "    message TEXT NOT NULL,"
                           "    kind INTEGER NOT NULL,"
                           "    is_error INTEGER NOT NULL,"
                           "    confirmed INTEGER NOT NULL"
                           ");";
    (void)sqlite3_exec(db, sql_cfg, NULL, NULL, NULL);
    (void)sqlite3_exec(db, sql_logs, NULL, NULL, NULL);
}

static void save_config_to_db_locked(void) {
    sqlite3 *db = nk_db_get_handle();
    if (db == NULL) {
        return;
    }
    ensure_db_tables();

    const char *sql =
        "INSERT OR REPLACE INTO automode_config ("
        "id, enabled, state, pause_reason, "
        "weekday_alarm_enabled, weekday_alarm_hour, weekday_alarm_min, "
        "weekend_alarm_enabled, weekend_alarm_hour, weekend_alarm_min, "
        "open_lead_min, skip_next_open, skip_target_day, "
        "last_auto_opened_day, suppressed_open_day, pause_notified"
        ") VALUES (1, ?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15);";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return;
    }

    sqlite3_bind_int(stmt, 1, s_ctx.enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 2, (int)s_ctx.state);
    sqlite3_bind_int(stmt, 3, (int)s_ctx.pause_reason);
    sqlite3_bind_int(stmt, 4, s_ctx.config.weekday_alarm_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 5, s_ctx.config.weekday_alarm_hour);
    sqlite3_bind_int(stmt, 6, s_ctx.config.weekday_alarm_min);
    sqlite3_bind_int(stmt, 7, s_ctx.config.weekend_alarm_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 8, s_ctx.config.weekend_alarm_hour);
    sqlite3_bind_int(stmt, 9, s_ctx.config.weekend_alarm_min);
    sqlite3_bind_int(stmt, 10, s_ctx.config.open_lead_min);
    sqlite3_bind_int(stmt, 11, s_ctx.skip_next_open ? 1 : 0);
    sqlite3_bind_int(stmt, 12, s_ctx.skip_target_day);
    sqlite3_bind_int(stmt, 13, s_ctx.last_auto_opened_day);
    sqlite3_bind_int(stmt, 14, s_ctx.suppressed_open_day);
    sqlite3_bind_int(stmt, 15, s_ctx.pause_notified ? 1 : 0);

    (void)sqlite3_step(stmt);
    sqlite3_finalize(stmt);
}

static void insert_log_to_db_locked(const nk_automode_log_entry *entry) {
    sqlite3 *db = nk_db_get_handle();
    if (db == NULL || entry == NULL) {
        return;
    }
    ensure_db_tables();

    const char *sql = "INSERT INTO automode_logs "
                      "(timestamp_ms, when_text, message, kind, is_error, confirmed) "
                      "VALUES (?1, ?2, ?3, ?4, ?5, ?6);";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, entry->timestamp_ms);
        sqlite3_bind_text(stmt, 2, entry->when_text, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, entry->message, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 4, (int)entry->kind);
        sqlite3_bind_int(stmt, 5, entry->is_error ? 1 : 0);
        sqlite3_bind_int(stmt, 6, entry->confirmed ? 1 : 0);
        (void)sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    /* 最新 20 件だけ保持して古い行を掃除する */
    (void)sqlite3_exec(db,
                       "DELETE FROM automode_logs WHERE id NOT IN ("
                       "SELECT id FROM automode_logs ORDER BY id DESC LIMIT 20);",
                       NULL, NULL, NULL);
}

static void load_from_db_locked(void) {
    sqlite3 *db = nk_db_get_handle();
    if (db == NULL) {
        return;
    }
    ensure_db_tables();

    const char *sql_cfg = "SELECT enabled, state, pause_reason, "
                          "weekday_alarm_enabled, weekday_alarm_hour, weekday_alarm_min, "
                          "weekend_alarm_enabled, weekend_alarm_hour, weekend_alarm_min, "
                          "open_lead_min, skip_next_open, skip_target_day, "
                          "last_auto_opened_day, suppressed_open_day, pause_notified "
                          "FROM automode_config WHERE id = 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql_cfg, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            s_ctx.enabled = sqlite3_column_int(stmt, 0) != 0;
            s_ctx.state = (nk_automode_state)sqlite3_column_int(stmt, 1);
            s_ctx.pause_reason = (nk_automode_pause_reason)sqlite3_column_int(stmt, 2);
            s_ctx.config.weekday_alarm_enabled = sqlite3_column_int(stmt, 3) != 0;
            s_ctx.config.weekday_alarm_hour = sqlite3_column_int(stmt, 4);
            s_ctx.config.weekday_alarm_min = sqlite3_column_int(stmt, 5);
            s_ctx.config.weekend_alarm_enabled = sqlite3_column_int(stmt, 6) != 0;
            s_ctx.config.weekend_alarm_hour = sqlite3_column_int(stmt, 7);
            s_ctx.config.weekend_alarm_min = sqlite3_column_int(stmt, 8);
            int lead = sqlite3_column_int(stmt, 9);
            if (lead < NK_AUTOMODE_LEAD_MIN_MIN || lead > NK_AUTOMODE_LEAD_MIN_MAX) {
                lead = NK_AUTOMODE_LEAD_MIN_DEFAULT;
            }
            s_ctx.config.open_lead_min = lead;
            s_ctx.skip_next_open = sqlite3_column_int(stmt, 10) != 0;
            s_ctx.skip_target_day = sqlite3_column_int(stmt, 11);
            s_ctx.last_auto_opened_day = sqlite3_column_int(stmt, 12);
            s_ctx.suppressed_open_day = sqlite3_column_int(stmt, 13);
            s_ctx.pause_notified = sqlite3_column_int(stmt, 14) != 0;
        }
        sqlite3_finalize(stmt);
    }

    const char *sql_logs = "SELECT timestamp_ms, when_text, message, kind, is_error, confirmed "
                           "FROM automode_logs ORDER BY id DESC LIMIT 5;";
    stmt = NULL;
    if (sqlite3_prepare_v2(db, sql_logs, -1, &stmt, NULL) == SQLITE_OK) {
        s_ctx.log_count = 0;
        while (s_ctx.log_count < NK_AUTOMODE_MAX_LOGS && sqlite3_step(stmt) == SQLITE_ROW) {
            nk_automode_log_entry *e = &s_ctx.logs[s_ctx.log_count++];
            memset(e, 0, sizeof(*e));
            e->timestamp_ms = sqlite3_column_int64(stmt, 0);
            copy_str(e->when_text, sizeof(e->when_text),
                     (const char *)sqlite3_column_text(stmt, 1));
            copy_str(e->message, sizeof(e->message), (const char *)sqlite3_column_text(stmt, 2));
            e->kind = (nk_automode_action_kind)sqlite3_column_int(stmt, 3);
            e->is_error = sqlite3_column_int(stmt, 4) != 0;
            e->confirmed = sqlite3_column_int(stmt, 5) != 0;
        }
        sqlite3_finalize(stmt);
    }
}

static void push_log_locked(const nk_automode_ops *ops, nk_automode_action_kind kind,
                            const char *message, bool is_error, bool confirmed) {
    int64_t now_ms = call_now_ms(ops);
    nk_automode_local_time lt;
    memset(&lt, 0, sizeof(lt));
    (void)call_to_local(ops, now_ms, &lt);

    nk_automode_log_entry entry;
    memset(&entry, 0, sizeof(entry));
    entry.timestamp_ms = now_ms;
    format_when_relative(&lt, &lt, entry.when_text, sizeof(entry.when_text));
    copy_str(entry.message, sizeof(entry.message), message);
    entry.kind = kind;
    entry.is_error = is_error;
    entry.confirmed = confirmed;

    int limit =
        s_ctx.log_count < NK_AUTOMODE_MAX_LOGS ? s_ctx.log_count : (NK_AUTOMODE_MAX_LOGS - 1);
    for (int i = limit; i > 0; i--) {
        s_ctx.logs[i] = s_ctx.logs[i - 1];
    }
    s_ctx.logs[0] = entry;
    if (s_ctx.log_count < NK_AUTOMODE_MAX_LOGS) {
        s_ctx.log_count++;
    }
    insert_log_to_db_locked(&entry);
}

/* ---------------------------------------------------------------- 次回予定計算・スケジュール同期
 */

static bool day_alarm_setting(const nk_automode_config *cfg, int wday, int *out_hour,
                              int *out_min) {
    if (is_weekday_num(wday)) {
        if (!cfg->weekday_alarm_enabled) {
            return false;
        }
        *out_hour = cfg->weekday_alarm_hour;
        *out_min = cfg->weekday_alarm_min;
        return true;
    }
    if (!cfg->weekend_alarm_enabled) {
        return false;
    }
    *out_hour = cfg->weekend_alarm_hour;
    *out_min = cfg->weekend_alarm_min;
    return true;
}

static void compute_next_plan_internal(const nk_automode_ops *ops, const nk_automode_config *cfg,
                                       bool skip_next_open, int skip_target_day,
                                       int last_auto_opened_day, int suppressed_open_day,
                                       nk_automode_next_plan *out_plan) {
    memset(out_plan, 0, sizeof(*out_plan));

    int64_t now_ms = call_now_ms(ops);
    nk_automode_local_time now_lt;
    memset(&now_lt, 0, sizeof(now_lt));
    if (!call_to_local(ops, now_ms, &now_lt)) {
        copy_str(out_plan->summary, sizeof(out_plan->summary), "予定を計算できませんでした");
        return;
    }

    int today_key = make_day_key(now_lt.year, now_lt.mon, now_lt.mday);
    int tom_y = 0, tom_m = 0, tom_d = 0;
    advance_ymd(now_lt.year, now_lt.mon, now_lt.mday, 1, &tom_y, &tom_m, &tom_d);
    int tomorrow_key = make_day_key(tom_y, tom_m, tom_d);

    int next_alarm_day_key = 0;
    int next_open_day_key = 0;

    for (int d = 0; d <= 7; d++) {
        int y = 0, m = 0, mday = 0;
        advance_ymd(now_lt.year, now_lt.mon, now_lt.mday, d, &y, &m, &mday);
        int wday = calc_wday(y, m, mday);
        int h = 0, min_v = 0;
        if (!day_alarm_setting(cfg, wday, &h, &min_v)) {
            continue;
        }

        nk_automode_local_time alarm_lt;
        memset(&alarm_lt, 0, sizeof(alarm_lt));
        alarm_lt.year = y;
        alarm_lt.mon = m;
        alarm_lt.mday = mday;
        alarm_lt.wday = wday;
        alarm_lt.hour = h;
        alarm_lt.min = min_v;
        alarm_lt.sec = 0;

        int64_t alarm_ms = call_from_local(ops, &alarm_lt);
        int64_t open_ms = alarm_ms - (int64_t)cfg->open_lead_min * 60000LL;
        int dkey = make_day_key(y, m, mday);

        if (!out_plan->has_alarm && alarm_ms > now_ms) {
            out_plan->has_alarm = true;
            out_plan->alarm_ms = alarm_ms;
            out_plan->alarm_local = alarm_lt;
            next_alarm_day_key = dkey;
        }

        if (!out_plan->has_curtain_open && open_ms > now_ms) {
            if (dkey == suppressed_open_day) {
                out_plan->curtain_open_suppressed = true;
                continue;
            }
            if (dkey == last_auto_opened_day) {
                continue;
            }
            nk_automode_local_time open_lt;
            memset(&open_lt, 0, sizeof(open_lt));
            (void)call_to_local(ops, open_ms, &open_lt);

            out_plan->has_curtain_open = true;
            out_plan->curtain_open_ms = open_ms;
            out_plan->curtain_open_local = open_lt;
            next_open_day_key = dkey;
            if (skip_next_open && skip_target_day == dkey) {
                out_plan->curtain_open_skipped = true;
            }
        }

        if (out_plan->has_alarm && out_plan->has_curtain_open) {
            break;
        }
    }

    if (out_plan->has_alarm && next_alarm_day_key == suppressed_open_day) {
        out_plan->curtain_open_suppressed = true;
    }

    if (!out_plan->has_alarm) {
        copy_str(out_plan->summary, sizeof(out_plan->summary),
                 "起きる時刻のアラームがオフのため予定はありません");
        return;
    }

    char day_prefix[32];
    if (next_alarm_day_key == today_key) {
        copy_str(day_prefix, sizeof(day_prefix), "今日");
    } else if (next_alarm_day_key == tomorrow_key) {
        (void)snprintf(day_prefix, sizeof(day_prefix), "あす（%s）",
                       wday_jp(out_plan->alarm_local.wday));
    } else {
        (void)snprintf(day_prefix, sizeof(day_prefix), "%d月%d日（%s）", out_plan->alarm_local.mon,
                       out_plan->alarm_local.mday, wday_jp(out_plan->alarm_local.wday));
    }

    if (out_plan->curtain_open_skipped && next_open_day_key == next_alarm_day_key) {
        if (next_alarm_day_key == today_key) {
            (void)snprintf(out_plan->summary, sizeof(out_plan->summary),
                           "今朝は開けません（スキップ）・%d:%02d アラーム",
                           out_plan->alarm_local.hour, out_plan->alarm_local.min);
        } else {
            (void)snprintf(out_plan->summary, sizeof(out_plan->summary),
                           "明日の朝は開けません（スキップ）・%d:%02d アラーム",
                           out_plan->alarm_local.hour, out_plan->alarm_local.min);
        }
        return;
    }

    if (out_plan->curtain_open_suppressed && next_alarm_day_key == today_key) {
        (void)snprintf(out_plan->summary, sizeof(out_plan->summary),
                       "今朝は手動で閉めたため開け直しません・%d:%02d アラーム",
                       out_plan->alarm_local.hour, out_plan->alarm_local.min);
        return;
    }

    if (out_plan->has_curtain_open && next_open_day_key == next_alarm_day_key) {
        (void)snprintf(out_plan->summary, sizeof(out_plan->summary),
                       "%s %d:%02d カーテンを開ける・%d:%02d アラーム", day_prefix,
                       out_plan->curtain_open_local.hour, out_plan->curtain_open_local.min,
                       out_plan->alarm_local.hour, out_plan->alarm_local.min);
        return;
    }

    /* 今日のアラームはこれからだが開け時刻はすでに過ぎている場合 */
    (void)snprintf(out_plan->summary, sizeof(out_plan->summary), "%s %d:%02d アラーム", day_prefix,
                   out_plan->alarm_local.hour, out_plan->alarm_local.min);
}

static void sync_platform_schedules(void) {
    if (!s_initialized) {
        return;
    }
    nk_automode_ops ops = snapshot_ops();

    bool enabled = false;
    nk_automode_state st = NK_AUTOMODE_OFF;
    nk_automode_config cfg;
    bool skip_on = false;
    int skip_day = 0;
    int last_open_day = 0;
    int supp_day = 0;

    SDL_LockMutex(s_ctx.lock);
    enabled = s_ctx.enabled;
    st = s_ctx.state;
    cfg = s_ctx.config;
    skip_on = s_ctx.skip_next_open;
    skip_day = s_ctx.skip_target_day;
    last_open_day = s_ctx.last_auto_opened_day;
    supp_day = s_ctx.suppressed_open_day;
    SDL_UnlockMutex(s_ctx.lock);

    if (!enabled) {
        if (ops.cancel_schedule != NULL) {
            ops.cancel_schedule(NK_AUTOMODE_SCHED_ID_ALARM, ops.userdata);
            ops.cancel_schedule(NK_AUTOMODE_SCHED_ID_CURTAIN_OPEN, ops.userdata);
        }
        nk_curtain_set_manual_schedule_suppressed(false);
        return;
    }

    nk_curtain_set_manual_schedule_suppressed(true);

    nk_automode_next_plan plan;
    compute_next_plan_internal(&ops, &cfg, skip_on, skip_day, last_open_day, supp_day, &plan);

    /* アラームはカーテンの成否に左右されず常に登録する（ADR-0009） */
    if (plan.has_alarm) {
        if (ops.schedule_alarm != NULL) {
            char body[96];
            (void)snprintf(body, sizeof(body), "%d:%02d のアラーム（自動モード）",
                           plan.alarm_local.hour, plan.alarm_local.min);
            (void)ops.schedule_alarm(NK_AUTOMODE_SCHED_ID_ALARM, plan.alarm_ms, "起きる時刻です",
                                     body, ops.userdata);
        }
    } else if (ops.cancel_schedule != NULL) {
        ops.cancel_schedule(NK_AUTOMODE_SCHED_ID_ALARM, ops.userdata);
    }

    /* カーテン静音開け（スキップ対象朝でも時刻到来でスキップ消化＋翌々朝再登録するため予約する） */
    if (plan.has_curtain_open && st == NK_AUTOMODE_ACTIVE) {
        if (ops.schedule_curtain_open != NULL) {
            char body[96];
            (void)snprintf(body, sizeof(body), "アラームの %d 分前に静音で開けます",
                           cfg.open_lead_min);
            (void)ops.schedule_curtain_open(NK_AUTOMODE_SCHED_ID_CURTAIN_OPEN, plan.curtain_open_ms,
                                            "カーテンを開けます", body, ops.userdata);
        }
    } else if (ops.cancel_schedule != NULL) {
        ops.cancel_schedule(NK_AUTOMODE_SCHED_ID_CURTAIN_OPEN, ops.userdata);
    }
}

/* ---------------------------------------------------------------- 一時停止遷移ヘルパー */

static void set_paused_state(const nk_automode_ops *ops, nk_automode_pause_reason reason) {
    bool should_notify = false;
    char reason_txt[128];
    char fix_txt[128];
    pause_reason_texts(reason, reason_txt, sizeof(reason_txt), fix_txt, sizeof(fix_txt));

    SDL_LockMutex(s_ctx.lock);
    if (!s_ctx.enabled) {
        SDL_UnlockMutex(s_ctx.lock);
        return;
    }
    bool changed = (s_ctx.state != NK_AUTOMODE_PAUSED) || (s_ctx.pause_reason != reason);
    s_ctx.state = NK_AUTOMODE_PAUSED;
    s_ctx.pause_reason = reason;
    if (changed || !s_ctx.pause_notified) {
        should_notify = true;
        s_ctx.pause_notified = true;
        char log_msg[128];
        (void)snprintf(log_msg, sizeof(log_msg), "自動モードを一時停止しました：%s", reason_txt);
        push_log_locked(ops, NK_AUTOMODE_ACTION_PAUSED, log_msg, true, false);
    }
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    if (should_notify) {
        char body[192];
        (void)snprintf(body, sizeof(body), "%s。%s", reason_txt, fix_txt);
        call_post_notice(ops, NK_AUTOMODE_NOTICE_AUTOMODE, NK_AUTOMODE_NOTICE_ID_PAUSED,
                         "自動モードを一時停止しています", body);
    }
}

/* ---------------------------------------------------------------- 再試行つきカーテン自動操作 */

static bool wait_retry_cancelable(const nk_automode_ops *ops, int delay_ms, uint32_t start_gen) {
    if (delay_ms <= 0) {
        return true;
    }
    if (ops != NULL && ops->wait_ms != NULL) {
        bool ok = ops->wait_ms(delay_ms, ops->userdata);
        SDL_LockMutex(s_ctx.lock);
        bool still_valid = ok && s_ctx.enabled && (s_ctx.cancel_gen == start_gen);
        SDL_UnlockMutex(s_ctx.lock);
        return still_valid;
    }

    SDL_LockMutex(s_ctx.lock);
    if (s_ctx.enabled && s_ctx.cancel_gen == start_gen && s_ctx.cancel_cond != NULL) {
        (void)SDL_WaitConditionTimeout(s_ctx.cancel_cond, s_ctx.lock, (Sint32)delay_ms);
    }
    bool still_valid = s_ctx.enabled && (s_ctx.cancel_gen == start_gen);
    SDL_UnlockMutex(s_ctx.lock);
    return still_valid;
}

static nk_automode_exec_result execute_curtain_with_retries(const nk_automode_ops *ops,
                                                            bool is_open, const char *log_prefix,
                                                            int morning_day_key) {
    uint32_t start_gen = 0;
    int r1 = NK_AUTOMODE_RETRY1_DELAY_MS;
    int r2 = NK_AUTOMODE_RETRY2_DELAY_MS;

    SDL_LockMutex(s_ctx.lock);
    start_gen = s_ctx.cancel_gen;
    r1 = s_ctx.retry1_delay_ms;
    r2 = s_ctx.retry2_delay_ms;
    s_ctx.curtain_task_running = true;
    if (is_open) {
        s_ctx.attempting_open_day = morning_day_key;
    }
    SDL_UnlockMutex(s_ctx.lock);

    const int delays[3] = {0, r1, r2};
    nk_automode_exec_result last_res = NK_AUTOMODE_EXEC_FAILED_DEVICE;

    for (int attempt = 0; attempt < 3; attempt++) {
        if (delays[attempt] > 0) {
            if (!wait_retry_cancelable(ops, delays[attempt], start_gen)) {
                last_res = NK_AUTOMODE_EXEC_CANCELLED;
                break;
            }
        }

        SDL_LockMutex(s_ctx.lock);
        bool cancelled =
            !s_ctx.enabled || (s_ctx.cancel_gen != start_gen) ||
            (is_open && morning_day_key != 0 && s_ctx.suppressed_open_day == morning_day_key);
        SDL_UnlockMutex(s_ctx.lock);
        if (cancelled) {
            last_res = NK_AUTOMODE_EXEC_CANCELLED;
            break;
        }

        last_res = is_open ? call_curtain_open_quiet(ops, log_prefix)
                           : call_curtain_close(ops, log_prefix);

        SDL_LockMutex(s_ctx.lock);
        if (s_ctx.cancel_gen != start_gen || !s_ctx.enabled) {
            last_res = NK_AUTOMODE_EXEC_CANCELLED;
        }
        SDL_UnlockMutex(s_ctx.lock);

        if (last_res == NK_AUTOMODE_EXEC_CONFIRMED || last_res == NK_AUTOMODE_EXEC_UNCONFIRMED ||
            last_res == NK_AUTOMODE_EXEC_CANCELLED || last_res == NK_AUTOMODE_EXEC_FAILED_AUTH ||
            last_res == NK_AUTOMODE_EXEC_FAILED_DISCONN) {
            break;
        }
    }

    SDL_LockMutex(s_ctx.lock);
    s_ctx.curtain_task_running = false;
    if (is_open) {
        s_ctx.attempting_open_day = 0;
    }
    s_ctx.last_curtain_result = last_res;
    SDL_UnlockMutex(s_ctx.lock);
    return last_res;
}

static nk_result handle_curtain_action_outcome(const nk_automode_ops *ops, bool is_open,
                                               nk_automode_action_kind action_kind,
                                               const char *ok_text, int morning_day_key,
                                               nk_automode_exec_result res) {
    if (res == NK_AUTOMODE_EXEC_CANCELLED) {
        return NK_OK;
    }

    if (res == NK_AUTOMODE_EXEC_CONFIRMED) {
        SDL_LockMutex(s_ctx.lock);
        if (is_open && morning_day_key != 0) {
            s_ctx.last_auto_opened_day = morning_day_key;
        }
        if (s_ctx.enabled && s_ctx.state == NK_AUTOMODE_PAUSED &&
            s_ctx.pause_reason != NK_AUTOMODE_PAUSE_NO_EXACT_ALARM) {
            s_ctx.state = NK_AUTOMODE_ACTIVE;
            s_ctx.pause_reason = NK_AUTOMODE_PAUSE_NONE;
            s_ctx.pause_notified = false;
        }
        copy_str(s_ctx.last_curtain_message, sizeof(s_ctx.last_curtain_message), ok_text);
        push_log_locked(ops, action_kind, ok_text, false, true);
        save_config_to_db_locked();
        SDL_UnlockMutex(s_ctx.lock);

        if (is_open) {
            call_post_notice(ops, NK_AUTOMODE_NOTICE_AUTOMODE, NK_AUTOMODE_NOTICE_ID_RESULT,
                             "カーテンを開けました", ok_text);
        }
        return NK_OK;
    }

    if (res == NK_AUTOMODE_EXEC_UNCONFIRMED) {
        const char *msg = is_open ? "開ける命令は届きましたが、動いたか確認できませんでした"
                                  : "閉める命令は届きましたが、動いたか確認できませんでした";
        SDL_LockMutex(s_ctx.lock);
        if (is_open && morning_day_key != 0) {
            s_ctx.last_auto_opened_day = morning_day_key;
        }
        copy_str(s_ctx.last_curtain_message, sizeof(s_ctx.last_curtain_message), msg);
        push_log_locked(ops, action_kind, msg, true, false);
        save_config_to_db_locked();
        SDL_UnlockMutex(s_ctx.lock);

        call_post_notice(ops, NK_AUTOMODE_NOTICE_AUTOMODE, NK_AUTOMODE_NOTICE_ID_RESULT,
                         "カーテンの動作を確認できませんでした", msg);
        return NK_ERROR_IO;
    }

    /* 3 回失敗、または認証エラー・未接続 */
    const char *verb = is_open ? "自動で開けられませんでした" : "自動で閉められませんでした";
    char err_msg[128];
    (void)snprintf(err_msg, sizeof(err_msg), "%s：%s", verb, exec_failure_reason_text(res));

    SDL_LockMutex(s_ctx.lock);
    copy_str(s_ctx.last_curtain_message, sizeof(s_ctx.last_curtain_message), err_msg);
    push_log_locked(ops, action_kind, err_msg, true, false);
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    call_post_notice(ops, NK_AUTOMODE_NOTICE_AUTOMODE, NK_AUTOMODE_NOTICE_ID_RESULT,
                     is_open ? "カーテンを開けられませんでした" : "カーテンを閉められませんでした",
                     err_msg);

    if (res == NK_AUTOMODE_EXEC_FAILED_AUTH) {
        set_paused_state(ops, NK_AUTOMODE_PAUSE_CURTAIN_AUTH);
    } else if (res == NK_AUTOMODE_EXEC_FAILED_DISCONN) {
        set_paused_state(ops, NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED);
    } else {
        set_paused_state(ops, NK_AUTOMODE_PAUSE_CURTAIN_OFFLINE);
    }
    return NK_ERROR_IO;
}

/* ---------------------------------------------------------------- curtain コールバック接続 */

static void on_curtain_manual_action(nk_curtain_api_command cmd, int target_open_pct) {
    bool is_close = (cmd == NK_CURTAIN_API_CMD_CLOSE) ||
                    (cmd == NK_CURTAIN_API_CMD_SET_POSITION && target_open_pct <= 50);
    nk_automode_on_manual_curtain_action(is_close, target_open_pct);
}

static void on_curtain_conn_change(nk_curtain_conn_state conn_state) {
    (void)conn_state;
    if (s_initialized) {
        (void)nk_automode_refresh_readiness();
    }
}

/* ---------------------------------------------------------------- 公開 API */

void nk_automode_default_config(nk_automode_config *out_cfg) {
    if (out_cfg == NULL) {
        return;
    }
    out_cfg->weekday_alarm_enabled = true;
    out_cfg->weekday_alarm_hour = 6;
    out_cfg->weekday_alarm_min = 30;
    out_cfg->weekend_alarm_enabled = true;
    out_cfg->weekend_alarm_hour = 8;
    out_cfg->weekend_alarm_min = 0;
    out_cfg->open_lead_min = NK_AUTOMODE_LEAD_MIN_DEFAULT;
}

nk_result nk_automode_init(void) {
    if (s_initialized) {
        return NK_OK;
    }

    memset(&s_ctx, 0, sizeof(s_ctx));
    s_ctx.lock = SDL_CreateMutex();
    if (s_ctx.lock == NULL) {
        return NK_ERROR_MEMORY;
    }
    s_ctx.cancel_cond = SDL_CreateCondition();
    s_ctx.worker_done_cond = SDL_CreateCondition();
    if (s_ctx.cancel_cond == NULL || s_ctx.worker_done_cond == NULL) {
        if (s_ctx.cancel_cond != NULL) {
            SDL_DestroyCondition(s_ctx.cancel_cond);
        }
        if (s_ctx.worker_done_cond != NULL) {
            SDL_DestroyCondition(s_ctx.worker_done_cond);
        }
        SDL_DestroyMutex(s_ctx.lock);
        memset(&s_ctx, 0, sizeof(s_ctx));
        return NK_ERROR_MEMORY;
    }

    /* 初期値は必ずオフ（PRD 4.5 / ADR-0009） */
    s_ctx.enabled = false;
    s_ctx.state = NK_AUTOMODE_OFF;
    s_ctx.pause_reason = NK_AUTOMODE_PAUSE_NONE;
    nk_automode_default_config(&s_ctx.config);
    s_ctx.retry1_delay_ms = NK_AUTOMODE_RETRY1_DELAY_MS;
    s_ctx.retry2_delay_ms = NK_AUTOMODE_RETRY2_DELAY_MS;

    load_from_db_locked();
    s_initialized = true;

    nk_curtain_set_manual_action_callback(on_curtain_manual_action);
    nk_curtain_set_conn_change_callback(on_curtain_conn_change);
    if (s_ctx.enabled) {
        nk_curtain_set_manual_schedule_suppressed(true);
    }
    return NK_OK;
}

void nk_automode_deinit(void) {
    if (!s_initialized) {
        return;
    }

    nk_curtain_set_manual_action_callback(NULL);
    nk_curtain_set_conn_change_callback(NULL);
    nk_curtain_set_manual_schedule_suppressed(false);
    nk_curtain_cancel_auto();

    SDL_LockMutex(s_ctx.lock);
    s_ctx.cancel_gen++;
    if (s_ctx.cancel_cond != NULL) {
        SDL_BroadcastCondition(s_ctx.cancel_cond);
    }
    while (s_ctx.active_workers > 0) {
        SDL_WaitCondition(s_ctx.worker_done_cond, s_ctx.lock);
    }
    SDL_UnlockMutex(s_ctx.lock);

    if (s_ctx.worker_done_cond != NULL) {
        SDL_DestroyCondition(s_ctx.worker_done_cond);
        s_ctx.worker_done_cond = NULL;
    }
    if (s_ctx.cancel_cond != NULL) {
        SDL_DestroyCondition(s_ctx.cancel_cond);
        s_ctx.cancel_cond = NULL;
    }
    if (s_ctx.lock != NULL) {
        SDL_DestroyMutex(s_ctx.lock);
        s_ctx.lock = NULL;
    }
    s_initialized = false;
}

void nk_automode_set_ops(const nk_automode_ops *ops) {
    if (!s_initialized) {
        return;
    }
    SDL_LockMutex(s_ctx.lock);
    if (ops != NULL) {
        s_ctx.ops = *ops;
        s_ctx.has_custom_ops = true;
    } else {
        memset(&s_ctx.ops, 0, sizeof(s_ctx.ops));
        s_ctx.has_custom_ops = false;
    }
    SDL_UnlockMutex(s_ctx.lock);
}

void nk_automode_set_retry_delays_ms(int retry1_ms, int retry2_ms) {
    if (!s_initialized) {
        return;
    }
    SDL_LockMutex(s_ctx.lock);
    if (retry1_ms >= 0) {
        s_ctx.retry1_delay_ms = retry1_ms;
    }
    if (retry2_ms >= 0) {
        s_ctx.retry2_delay_ms = retry2_ms;
    }
    SDL_UnlockMutex(s_ctx.lock);
}

static bool validate_config(const nk_automode_config *cfg) {
    if (cfg == NULL) {
        return false;
    }
    if (cfg->weekday_alarm_hour < 0 || cfg->weekday_alarm_hour > 23 || cfg->weekday_alarm_min < 0 ||
        cfg->weekday_alarm_min > 59) {
        return false;
    }
    if (cfg->weekend_alarm_hour < 0 || cfg->weekend_alarm_hour > 23 || cfg->weekend_alarm_min < 0 ||
        cfg->weekend_alarm_min > 59) {
        return false;
    }
    if (cfg->open_lead_min < NK_AUTOMODE_LEAD_MIN_MIN ||
        cfg->open_lead_min > NK_AUTOMODE_LEAD_MIN_MAX) {
        return false;
    }
    return true;
}

nk_result nk_automode_set_config(const nk_automode_config *cfg) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    if (!validate_config(cfg)) {
        return NK_ERROR_ARGUMENT;
    }

    SDL_LockMutex(s_ctx.lock);
    s_ctx.config = *cfg;
    save_config_to_db_locked();
    bool enabled = s_ctx.enabled;
    SDL_UnlockMutex(s_ctx.lock);

    if (enabled) {
        sync_platform_schedules();
    }
    return NK_OK;
}

void nk_automode_format_explanation(const nk_automode_config *cfg,
                                    nk_automode_explanation *out_expl) {
    if (out_expl == NULL) {
        return;
    }
    nk_automode_config effective;
    if (cfg != NULL && validate_config(cfg)) {
        effective = *cfg;
    } else {
        nk_automode_default_config(&effective);
    }

    memset(out_expl, 0, sizeof(*out_expl));

    if (effective.weekday_alarm_enabled && effective.weekend_alarm_enabled) {
        (void)snprintf(out_expl->item1, sizeof(out_expl->item1),
                       "毎朝のアラームをセットします（平日 %d:%02d、休日 %d:%02d）",
                       effective.weekday_alarm_hour, effective.weekday_alarm_min,
                       effective.weekend_alarm_hour, effective.weekend_alarm_min);
    } else if (effective.weekday_alarm_enabled) {
        (void)snprintf(out_expl->item1, sizeof(out_expl->item1),
                       "毎朝のアラームをセットします（平日 %d:%02d、休日 オフ）",
                       effective.weekday_alarm_hour, effective.weekday_alarm_min);
    } else if (effective.weekend_alarm_enabled) {
        (void)snprintf(out_expl->item1, sizeof(out_expl->item1),
                       "毎朝のアラームをセットします（平日 オフ、休日 %d:%02d）",
                       effective.weekend_alarm_hour, effective.weekend_alarm_min);
    } else {
        copy_str(out_expl->item1, sizeof(out_expl->item1),
                 "毎朝のアラームをセットします（平日 オフ、休日 オフ）");
    }

    int wd_oh = 0, wd_om = 0;
    int we_oh = 0, we_om = 0;
    subtract_minutes_hhmm(effective.weekday_alarm_hour, effective.weekday_alarm_min,
                          effective.open_lead_min, &wd_oh, &wd_om);
    subtract_minutes_hhmm(effective.weekend_alarm_hour, effective.weekend_alarm_min,
                          effective.open_lead_min, &we_oh, &we_om);

    if (effective.weekday_alarm_enabled && effective.weekend_alarm_enabled) {
        (void)snprintf(out_expl->item2, sizeof(out_expl->item2),
                       "アラームの %d 分前に、静かにカーテンを開けます（平日 %d:%02d、休日 "
                       "%d:%02d）",
                       effective.open_lead_min, wd_oh, wd_om, we_oh, we_om);
    } else if (effective.weekday_alarm_enabled) {
        (void)snprintf(out_expl->item2, sizeof(out_expl->item2),
                       "アラームの %d 分前に、静かにカーテンを開けます（平日 %d:%02d）",
                       effective.open_lead_min, wd_oh, wd_om);
    } else if (effective.weekend_alarm_enabled) {
        (void)snprintf(out_expl->item2, sizeof(out_expl->item2),
                       "アラームの %d 分前に、静かにカーテンを開けます（休日 %d:%02d）",
                       effective.open_lead_min, we_oh, we_om);
    } else {
        (void)snprintf(out_expl->item2, sizeof(out_expl->item2),
                       "アラームの %d 分前に、静かにカーテンを開けます", effective.open_lead_min);
    }

    copy_str(out_expl->item3, sizeof(out_expl->item3),
             "「おやすみ」で計測を始めると、カーテンを閉めます");
    copy_str(out_expl->item4, sizeof(out_expl->item4),
             "アラームの前に「起きた」を押すと、その時点でカーテンを開けます");
    copy_str(out_expl->notice, sizeof(out_expl->notice),
             "アドバイスの内容を、自動で設定に反映することはありません。"
             "いつでも手動で操作でき、寝室の画面や通知から止められます。");
}

bool nk_automode_check_prerequisites(nk_automode_pause_reason *out_missing) {
    nk_automode_ops ops = snapshot_ops();
    if (!call_can_schedule_exact_alarm(&ops)) {
        if (out_missing != NULL) {
            *out_missing = NK_AUTOMODE_PAUSE_NO_EXACT_ALARM;
        }
        return false;
    }
    nk_automode_curtain_conn conn = call_get_curtain_conn(&ops);
    if (conn == NK_AUTOMODE_CONN_DISCONNECTED) {
        if (out_missing != NULL) {
            *out_missing = NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED;
        }
        return false;
    }
    if (conn == NK_AUTOMODE_CONN_OFFLINE) {
        if (out_missing != NULL) {
            *out_missing = NK_AUTOMODE_PAUSE_CURTAIN_OFFLINE;
        }
        return false;
    }
    if (out_missing != NULL) {
        *out_missing = NK_AUTOMODE_PAUSE_NONE;
    }
    return true;
}

bool nk_automode_open_exact_alarm_settings(void) {
    nk_automode_ops ops = snapshot_ops();
    if (ops.open_exact_alarm_settings != NULL) {
        return ops.open_exact_alarm_settings(ops.userdata);
    }
    SDL_Log("[AutoMode] 正確なアラームの許可設定画面を開きます（PC 版スタブ）");
    return true;
}

void nk_automode_compute_next_plan(nk_automode_next_plan *out_plan) {
    if (out_plan == NULL) {
        return;
    }
    if (!s_initialized) {
        memset(out_plan, 0, sizeof(*out_plan));
        return;
    }
    nk_automode_ops ops = snapshot_ops();
    nk_automode_config cfg;
    bool skip_on = false;
    int skip_day = 0;
    int last_open = 0;
    int supp_day = 0;

    SDL_LockMutex(s_ctx.lock);
    cfg = s_ctx.config;
    skip_on = s_ctx.skip_next_open;
    skip_day = s_ctx.skip_target_day;
    last_open = s_ctx.last_auto_opened_day;
    supp_day = s_ctx.suppressed_open_day;
    SDL_UnlockMutex(s_ctx.lock);

    compute_next_plan_internal(&ops, &cfg, skip_on, skip_day, last_open, supp_day, out_plan);
}

void nk_automode_get_snapshot(nk_automode_snapshot *out_snap) {
    if (out_snap == NULL) {
        return;
    }
    memset(out_snap, 0, sizeof(*out_snap));
    if (!s_initialized) {
        nk_automode_default_config(&out_snap->config);
        return;
    }

    nk_automode_ops ops = snapshot_ops();
    int64_t now_ms = call_now_ms(&ops);
    nk_automode_local_time now_lt;
    memset(&now_lt, 0, sizeof(now_lt));
    bool has_now = call_to_local(&ops, now_ms, &now_lt);

    SDL_LockMutex(s_ctx.lock);
    out_snap->enabled = s_ctx.enabled;
    out_snap->state = s_ctx.state;
    out_snap->pause_reason = s_ctx.pause_reason;
    pause_reason_texts(s_ctx.pause_reason, out_snap->pause_reason_text,
                       sizeof(out_snap->pause_reason_text), out_snap->pause_fix_text,
                       sizeof(out_snap->pause_fix_text));
    out_snap->config = s_ctx.config;
    out_snap->skip_next_open = s_ctx.skip_next_open;
    out_snap->skip_target_day = s_ctx.skip_target_day;
    out_snap->last_auto_opened_day = s_ctx.last_auto_opened_day;
    out_snap->suppressed_open_day = s_ctx.suppressed_open_day;
    out_snap->curtain_task_running = s_ctx.curtain_task_running;
    out_snap->last_curtain_result = s_ctx.last_curtain_result;
    copy_str(out_snap->last_curtain_message, sizeof(out_snap->last_curtain_message),
             s_ctx.last_curtain_message);
    out_snap->log_count = s_ctx.log_count;
    for (int i = 0; i < s_ctx.log_count; i++) {
        out_snap->logs[i] = s_ctx.logs[i];
        if (has_now && out_snap->logs[i].timestamp_ms > 0) {
            nk_automode_local_time ev_lt;
            memset(&ev_lt, 0, sizeof(ev_lt));
            if (call_to_local(&ops, out_snap->logs[i].timestamp_ms, &ev_lt)) {
                format_when_relative(&now_lt, &ev_lt, out_snap->logs[i].when_text,
                                     sizeof(out_snap->logs[i].when_text));
            }
        }
    }
    SDL_UnlockMutex(s_ctx.lock);

    compute_next_plan_internal(&ops, &out_snap->config, out_snap->skip_next_open,
                               out_snap->skip_target_day, out_snap->last_auto_opened_day,
                               out_snap->suppressed_open_day, &out_snap->next_plan);
    if (out_snap->skip_next_open && !out_snap->next_plan.curtain_open_skipped && has_now) {
        int today_key = make_day_key(now_lt.year, now_lt.mon, now_lt.mday);
        if (out_snap->skip_target_day > 0 && out_snap->skip_target_day < today_key) {
            out_snap->skip_next_open = false;
            out_snap->skip_target_day = 0;
        }
    }
}

nk_result nk_automode_enable(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_pause_reason missing = NK_AUTOMODE_PAUSE_NONE;
    if (!nk_automode_check_prerequisites(&missing)) {
        return NK_ERROR_PERMISSION_REQUIRED;
    }

    nk_automode_ops ops = snapshot_ops();

    SDL_LockMutex(s_ctx.lock);
    s_ctx.enabled = true;
    s_ctx.state = NK_AUTOMODE_ACTIVE;
    s_ctx.pause_reason = NK_AUTOMODE_PAUSE_NONE;
    s_ctx.pause_notified = false;
    s_ctx.skip_next_open = false;
    s_ctx.skip_target_day = 0;
    push_log_locked(&ops, NK_AUTOMODE_ACTION_ALARM_SET, "自動モードを有効にしました", false, true);
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    sync_platform_schedules();
    return NK_OK;
}

nk_result nk_automode_disable(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();

    nk_curtain_cancel_auto();

    SDL_LockMutex(s_ctx.lock);
    bool was_enabled = s_ctx.enabled;
    s_ctx.enabled = false;
    s_ctx.state = NK_AUTOMODE_OFF;
    s_ctx.pause_reason = NK_AUTOMODE_PAUSE_NONE;
    s_ctx.pause_notified = false;
    s_ctx.skip_next_open = false;
    s_ctx.skip_target_day = 0;
    s_ctx.cancel_gen++;
    if (s_ctx.cancel_cond != NULL) {
        SDL_BroadcastCondition(s_ctx.cancel_cond);
    }
    if (was_enabled) {
        push_log_locked(&ops, NK_AUTOMODE_ACTION_STOPPED, "自動モードを止めました", false, false);
    }
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    sync_platform_schedules();
    return NK_OK;
}

nk_result nk_automode_refresh_readiness(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }

    SDL_LockMutex(s_ctx.lock);
    bool enabled = s_ctx.enabled;
    SDL_UnlockMutex(s_ctx.lock);

    if (!enabled) {
        return NK_OK;
    }

    nk_automode_ops ops = snapshot_ops();
    nk_automode_pause_reason missing = NK_AUTOMODE_PAUSE_NONE;
    if (!nk_automode_check_prerequisites(&missing)) {
        set_paused_state(&ops, missing);
        sync_platform_schedules();
        return NK_OK;
    }

    SDL_LockMutex(s_ctx.lock);
    bool was_paused = (s_ctx.state == NK_AUTOMODE_PAUSED);
    if (s_ctx.enabled && was_paused) {
        s_ctx.state = NK_AUTOMODE_ACTIVE;
        s_ctx.pause_reason = NK_AUTOMODE_PAUSE_NONE;
        s_ctx.pause_notified = false;
        push_log_locked(&ops, NK_AUTOMODE_ACTION_ALARM_SET, "自動モードを再開しました", false,
                        true);
        save_config_to_db_locked();
    }
    SDL_UnlockMutex(s_ctx.lock);

    if (was_paused) {
        sync_platform_schedules();
    }
    return NK_OK;
}

nk_result nk_automode_skip_next_open(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();

    SDL_LockMutex(s_ctx.lock);
    if (!s_ctx.enabled) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_config cfg = s_ctx.config;
    int last_open = s_ctx.last_auto_opened_day;
    int supp_day = s_ctx.suppressed_open_day;
    SDL_UnlockMutex(s_ctx.lock);

    /* 次に来るカーテン自動開けの対象日（その開けが属するアラーム日）を求める */
    nk_automode_next_plan plan;
    compute_next_plan_internal(&ops, &cfg, false, 0, last_open, supp_day, &plan);
    if (!plan.has_curtain_open) {
        return NK_ERROR_NOT_RUNNING;
    }

    /* 開け時刻 + 前倒し分 = 対象アラーム日 */
    int64_t target_alarm_ms = plan.curtain_open_ms + (int64_t)cfg.open_lead_min * 60000LL;
    nk_automode_local_time target_lt;
    memset(&target_lt, 0, sizeof(target_lt));
    (void)call_to_local(&ops, target_alarm_ms, &target_lt);
    int target_day = make_day_key(target_lt.year, target_lt.mon, target_lt.mday);

    SDL_LockMutex(s_ctx.lock);
    if (!s_ctx.enabled) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_ERROR_NOT_RUNNING;
    }
    s_ctx.skip_next_open = true;
    s_ctx.skip_target_day = target_day;
    push_log_locked(&ops, NK_AUTOMODE_ACTION_SKIPPED, "次の 1 回のカーテン自動開けをスキップします",
                    false, false);
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    sync_platform_schedules();
    return NK_OK;
}

nk_result nk_automode_cancel_skip(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();

    SDL_LockMutex(s_ctx.lock);
    s_ctx.skip_next_open = false;
    s_ctx.skip_target_day = 0;
    push_log_locked(&ops, NK_AUTOMODE_ACTION_ALARM_SET, "スキップを取り消しました", false, false);
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    sync_platform_schedules();
    return NK_OK;
}

/* ---------------------------------------------------------------- ADR-0009 の 4 動作 */

/* 動作 1: 毎朝のアラーム時刻到来（カーテンの成否に左右されない） */
nk_result nk_automode_on_scheduled_alarm(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();
    int64_t now_ms = call_now_ms(&ops);
    nk_automode_local_time now_lt;
    memset(&now_lt, 0, sizeof(now_lt));
    (void)call_to_local(&ops, now_ms, &now_lt);
    int today_key = make_day_key(now_lt.year, now_lt.mon, now_lt.mday);

    SDL_LockMutex(s_ctx.lock);
    if (!s_ctx.enabled) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_OK;
    }
    /* 当日分のスキップが未消化で残っていればクリアする */
    if (s_ctx.skip_next_open && s_ctx.skip_target_day <= today_key) {
        s_ctx.skip_next_open = false;
        s_ctx.skip_target_day = 0;
    }
    char msg[96];
    (void)snprintf(msg, sizeof(msg), "アラームが鳴りました（%d:%02d）", now_lt.hour, now_lt.min);
    push_log_locked(&ops, NK_AUTOMODE_ACTION_ALARM_SET, msg, false, true);
    save_config_to_db_locked();
    SDL_UnlockMutex(s_ctx.lock);

    /* 翌朝のアラーム・カーテン開けを確実に再登録する */
    sync_platform_schedules();
    return NK_OK;
}

/* 動作 2: アラーム N 分前に静音モードでカーテンを開ける */
nk_result nk_automode_on_scheduled_curtain_open(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();
    int64_t now_ms = call_now_ms(&ops);
    nk_automode_local_time now_lt;
    memset(&now_lt, 0, sizeof(now_lt));
    if (!call_to_local(&ops, now_ms, &now_lt)) {
        return NK_ERROR_IO;
    }

    /* 0:05 のアラームに対して前日 23:55 に発火する場合も、属するアラーム日を計算する */
    SDL_LockMutex(s_ctx.lock);
    bool enabled = s_ctx.enabled;
    int lead_min = s_ctx.config.open_lead_min;
    SDL_UnlockMutex(s_ctx.lock);

    if (!enabled) {
        return NK_OK;
    }

    int64_t approx_alarm_ms = now_ms + (int64_t)lead_min * 60000LL;
    nk_automode_local_time alarm_day_lt;
    memset(&alarm_day_lt, 0, sizeof(alarm_day_lt));
    (void)call_to_local(&ops, approx_alarm_ms, &alarm_day_lt);
    int morning_day = make_day_key(alarm_day_lt.year, alarm_day_lt.mon, alarm_day_lt.mday);

    SDL_LockMutex(s_ctx.lock);
    if (!s_ctx.enabled) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_OK;
    }

    /* 1. スキップ判定（次の 1 回だけスキップ） */
    if (s_ctx.skip_next_open && s_ctx.skip_target_day == morning_day) {
        s_ctx.skip_next_open = false;
        s_ctx.skip_target_day = 0;
        push_log_locked(&ops, NK_AUTOMODE_ACTION_SKIPPED,
                        "スキップ設定のため、今朝はカーテンを開けませんでした", false, false);
        save_config_to_db_locked();
        SDL_UnlockMutex(s_ctx.lock);
        sync_platform_schedules();
        return NK_OK;
    }

    /* 2. 手動優先：自動で開けたあとに手動で閉めた朝は開け直さない */
    if (s_ctx.suppressed_open_day == morning_day) {
        SDL_UnlockMutex(s_ctx.lock);
        sync_platform_schedules();
        return NK_OK;
    }

    /* 3. 今朝すでに自動開け済み（早起き等）なら二重に開けない */
    if (s_ctx.last_auto_opened_day == morning_day) {
        SDL_UnlockMutex(s_ctx.lock);
        sync_platform_schedules();
        return NK_OK;
    }
    SDL_UnlockMutex(s_ctx.lock);

    /* 4. 接続確認（未接続なら一時停止し、勝手にオフにしない） */
    nk_automode_curtain_conn conn = call_get_curtain_conn(&ops);
    if (conn == NK_AUTOMODE_CONN_DISCONNECTED) {
        set_paused_state(&ops, NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED);
        sync_platform_schedules();
        return NK_ERROR_PERMISSION_REQUIRED;
    }

    /* 5. 静音モードで開ける（失敗時は 15 秒後・60 秒後に再試行） */
    nk_automode_exec_result res = execute_curtain_with_retries(&ops, true, "自動で", morning_day);
    nk_result out_rc =
        handle_curtain_action_outcome(&ops, true, NK_AUTOMODE_ACTION_CURTAIN_OPEN_QUIET,
                                      "自動で開けました（確認済み）", morning_day, res);

    sync_platform_schedules();
    return out_rc;
}

/* 動作 3: 「おやすみ」で計測を始めたら、カーテンを閉める */
nk_result nk_automode_on_sleep_start(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();

    SDL_LockMutex(s_ctx.lock);
    bool enabled = s_ctx.enabled;
    SDL_UnlockMutex(s_ctx.lock);
    if (!enabled) {
        return NK_OK;
    }

    nk_automode_curtain_conn conn = call_get_curtain_conn(&ops);
    if (conn == NK_AUTOMODE_CONN_DISCONNECTED) {
        set_paused_state(&ops, NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED);
        return NK_ERROR_PERMISSION_REQUIRED;
    }

    nk_automode_exec_result res = execute_curtain_with_retries(&ops, false, "おやすみで", 0);
    return handle_curtain_action_outcome(&ops, false, NK_AUTOMODE_ACTION_CURTAIN_CLOSE_SLEEP,
                                         "おやすみで閉めました（確認済み）", 0, res);
}

/* 動作 4: アラームより前に「起きた」を押したら、その時点でカーテンを開ける */
nk_result nk_automode_on_wake_up(void) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    nk_automode_ops ops = snapshot_ops();
    int64_t now_ms = call_now_ms(&ops);
    nk_automode_local_time now_lt;
    memset(&now_lt, 0, sizeof(now_lt));
    if (!call_to_local(&ops, now_ms, &now_lt)) {
        return NK_ERROR_IO;
    }

    nk_automode_config cfg;
    SDL_LockMutex(s_ctx.lock);
    bool enabled = s_ctx.enabled;
    cfg = s_ctx.config;
    SDL_UnlockMutex(s_ctx.lock);

    if (!enabled) {
        return NK_OK;
    }

    /* 今日のアラーム時刻より前か判定する */
    int alarm_h = 0, alarm_m = 0;
    if (!day_alarm_setting(&cfg, now_lt.wday, &alarm_h, &alarm_m)) {
        return NK_OK;
    }

    nk_automode_local_time today_alarm_lt = now_lt;
    today_alarm_lt.hour = alarm_h;
    today_alarm_lt.min = alarm_m;
    today_alarm_lt.sec = 0;
    int64_t today_alarm_ms = call_from_local(&ops, &today_alarm_lt);
    if (now_ms >= today_alarm_ms) {
        /* アラーム時刻以降は動作 4 の対象外 */
        return NK_OK;
    }

    int today_key = make_day_key(now_lt.year, now_lt.mon, now_lt.mday);

    SDL_LockMutex(s_ctx.lock);
    if (!s_ctx.enabled) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_OK;
    }

    /* 手動で閉めた朝は開け直さない */
    if (s_ctx.suppressed_open_day == today_key) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_OK;
    }

    /* 今朝すでに自動で開け済みなら重複して開けない */
    if (s_ctx.last_auto_opened_day == today_key) {
        SDL_UnlockMutex(s_ctx.lock);
        return NK_OK;
    }

    /* 次の 1 回だけスキップ対象なら開けずにスキップ消化 */
    if (s_ctx.skip_next_open && s_ctx.skip_target_day == today_key) {
        s_ctx.skip_next_open = false;
        s_ctx.skip_target_day = 0;
        push_log_locked(&ops, NK_AUTOMODE_ACTION_SKIPPED,
                        "スキップ設定のため、起床時の自動開けを見送りました", false, false);
        save_config_to_db_locked();
        SDL_UnlockMutex(s_ctx.lock);
        sync_platform_schedules();
        return NK_OK;
    }
    SDL_UnlockMutex(s_ctx.lock);

    nk_automode_curtain_conn conn = call_get_curtain_conn(&ops);
    if (conn == NK_AUTOMODE_CONN_DISCONNECTED) {
        set_paused_state(&ops, NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED);
        return NK_ERROR_PERMISSION_REQUIRED;
    }

    nk_automode_exec_result res =
        execute_curtain_with_retries(&ops, true, "起きた時点で", today_key);
    nk_result out_rc =
        handle_curtain_action_outcome(&ops, true, NK_AUTOMODE_ACTION_CURTAIN_OPEN_WAKE,
                                      "起きた時点で開けました（確認済み）", today_key, res);

    sync_platform_schedules();
    return out_rc;
}

/* ---------------------------------------------------------------- 非同期ワーカー（UI スレッド用）
 */

static int SDLCALL automode_worker_thread(void *userdata) {
    worker_job_kind job = (worker_job_kind)(intptr_t)userdata;
    if (job == WORKER_JOB_SLEEP_START) {
        (void)nk_automode_on_sleep_start();
    } else if (job == WORKER_JOB_WAKE_UP) {
        (void)nk_automode_on_wake_up();
    } else if (job == WORKER_JOB_SCHEDULED_OPEN) {
        (void)nk_automode_on_scheduled_curtain_open();
    }

    SDL_LockMutex(s_ctx.lock);
    s_ctx.active_workers--;
    if (s_ctx.active_workers <= 0 && s_ctx.worker_done_cond != NULL) {
        SDL_BroadcastCondition(s_ctx.worker_done_cond);
    }
    SDL_UnlockMutex(s_ctx.lock);
    return 0;
}

static nk_result launch_automode_worker(worker_job_kind job) {
    if (!s_initialized) {
        return NK_ERROR_NOT_RUNNING;
    }
    SDL_LockMutex(s_ctx.lock);
    s_ctx.active_workers++;
    SDL_UnlockMutex(s_ctx.lock);

    SDL_Thread *th = SDL_CreateThread(automode_worker_thread, "nk-automode", (void *)(intptr_t)job);
    if (th == NULL) {
        SDL_LockMutex(s_ctx.lock);
        s_ctx.active_workers--;
        if (s_ctx.active_workers <= 0 && s_ctx.worker_done_cond != NULL) {
            SDL_BroadcastCondition(s_ctx.worker_done_cond);
        }
        SDL_UnlockMutex(s_ctx.lock);
        return NK_ERROR_IO;
    }
    SDL_DetachThread(th);
    return NK_OK;
}

nk_result nk_automode_on_sleep_start_async(void) {
    return launch_automode_worker(WORKER_JOB_SLEEP_START);
}

nk_result nk_automode_on_wake_up_async(void) {
    return launch_automode_worker(WORKER_JOB_WAKE_UP);
}

nk_result nk_automode_run_scheduled_open_async(void) {
    return launch_automode_worker(WORKER_JOB_SCHEDULED_OPEN);
}

/* ---------------------------------------------------------------- 手動優先・通知アクション */

void nk_automode_on_manual_curtain_action(bool is_close_action, int target_open_pct) {
    (void)target_open_pct;
    if (!s_initialized) {
        return;
    }
    nk_automode_ops ops = snapshot_ops();
    int64_t now_ms = call_now_ms(&ops);
    nk_automode_local_time now_lt;
    memset(&now_lt, 0, sizeof(now_lt));
    (void)call_to_local(&ops, now_ms, &now_lt);
    int today_key = make_day_key(now_lt.year, now_lt.mon, now_lt.mday);

    int tom_y = 0, tom_m = 0, tom_d = 0;
    advance_ymd(now_lt.year, now_lt.mon, now_lt.mday, 1, &tom_y, &tom_m, &tom_d);
    int tomorrow_key = make_day_key(tom_y, tom_m, tom_d);

    nk_curtain_cancel_auto();

    bool changed = false;
    SDL_LockMutex(s_ctx.lock);
    bool was_running = s_ctx.curtain_task_running;
    int attempting_day = s_ctx.attempting_open_day;

    /* 実行中の自動動作（再試行を含む）はいつでも手動操作で取り消す */
    s_ctx.cancel_gen++;
    if (s_ctx.cancel_cond != NULL) {
        SDL_BroadcastCondition(s_ctx.cancel_cond);
    }

    if (was_running) {
        push_log_locked(&ops, NK_AUTOMODE_ACTION_MANUAL_OVERRIDE,
                        "手動操作を優先したため、自動動作を取り消しました", false, false);
        changed = true;
    }

    /* 自動で開けたあとに手動で閉めたら、その朝は開け直さない（ADR-0009） */
    if (is_close_action && s_ctx.enabled) {
        int suppress_day = 0;
        if (s_ctx.last_auto_opened_day == today_key || attempting_day == today_key) {
            suppress_day = today_key;
        } else if (s_ctx.last_auto_opened_day == tomorrow_key || attempting_day == tomorrow_key) {
            suppress_day = tomorrow_key;
        }
        if (suppress_day != 0 && s_ctx.suppressed_open_day != suppress_day) {
            s_ctx.suppressed_open_day = suppress_day;
            push_log_locked(&ops, NK_AUTOMODE_ACTION_SUPPRESSED_MANUAL,
                            "手動で閉めたため、今朝は自動で開け直しません", false, false);
            changed = true;
        }
    }

    if (changed) {
        save_config_to_db_locked();
    }
    SDL_UnlockMutex(s_ctx.lock);

    if (changed) {
        sync_platform_schedules();
    }
}

nk_result nk_automode_handle_notification_action(int action, int id) {
    (void)id;
    if (!s_initialized) {
        nk_result rc = nk_automode_init();
        if (rc != NK_OK) {
            return rc;
        }
    }
    if (action == NK_AUTOMODE_ACT_OFF) {
        return nk_automode_disable();
    }
    if (action == NK_AUTOMODE_ACT_SKIP) {
        return nk_automode_skip_next_open();
    }
    return NK_ERROR_ARGUMENT;
}

void nk_on_notification_action(int action, int id) {
    (void)nk_automode_handle_notification_action(action, id);
}
