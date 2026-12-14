#include "automode.h"
#include "curtain.h"
#include "nk_db.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- TZ 非依存の差し替え時計 */

static int64_t days_from_civil(int y, int m, int d) {
    y -= (m <= 2) ? 1 : 0;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = (int64_t)y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int *out_y, int *out_m, int *out_d, int *out_wday) {
    int64_t z2 = z + 719468;
    int64_t era = (z2 >= 0 ? z2 : z2 - 146096) / 146097;
    int64_t doe = z2 - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2) ? 1 : 0;

    int w = (int)((z + 4) % 7);
    if (w < 0) {
        w += 7;
    }
    *out_y = (int)y;
    *out_m = (int)m;
    *out_d = (int)d;
    *out_wday = w;
}

typedef struct {
    int64_t now_ms;

    nk_automode_curtain_conn curtain_conn;
    bool exact_alarm_allowed;

    nk_automode_exec_result open_results[8];
    int open_result_count;
    int open_calls;

    nk_automode_exec_result close_results[8];
    int close_result_count;
    int close_calls;

    int wait_delays[8];
    int wait_calls;
    int manual_interrupt_on_wait; /* >0 ならその番目の wait 中に手動操作を割り込ませる */
    bool manual_interrupt_is_close;

    int alarm_sched_calls;
    int64_t last_alarm_ms;
    int curtain_sched_calls;
    int64_t last_curtain_open_ms;
    int cancel_calls;
    int last_cancelled_id;

    int notice_calls;
    int last_notice_kind;
    int last_notice_id;
    char last_notice_title[128];
    char last_notice_body[256];
} fake_env;

static fake_env s_env;

static int64_t fake_now_ms(void *ud) {
    fake_env *env = (fake_env *)ud;
    return env->now_ms;
}

static bool fake_to_local(int64_t epoch_ms, nk_automode_local_time *out_local, void *ud) {
    (void)ud;
    int64_t total_sec = epoch_ms / 1000LL;
    int64_t days = total_sec / 86400LL;
    int64_t rem = total_sec % 86400LL;
    if (rem < 0) {
        rem += 86400LL;
        days -= 1;
    }
    int y = 0, m = 0, d = 0, w = 0;
    civil_from_days(days, &y, &m, &d, &w);
    out_local->year = y;
    out_local->mon = m;
    out_local->mday = d;
    out_local->wday = w;
    out_local->hour = (int)(rem / 3600LL);
    out_local->min = (int)((rem % 3600LL) / 60LL);
    out_local->sec = (int)(rem % 60LL);
    return true;
}

static int64_t fake_from_local(const nk_automode_local_time *local, void *ud) {
    (void)ud;
    int64_t days = days_from_civil(local->year, local->mon, local->mday);
    int64_t sec = days * 86400LL + (int64_t)local->hour * 3600LL + (int64_t)local->min * 60LL +
                  (int64_t)local->sec;
    return sec * 1000LL;
}

static void set_clock(int y, int m, int d, int hour, int min, int sec) {
    nk_automode_local_time lt = {y, m, d, 0, hour, min, sec};
    s_env.now_ms = fake_from_local(&lt, &s_env);
}

static bool fake_wait_ms(int delay_ms, void *ud) {
    fake_env *env = (fake_env *)ud;
    if (env->wait_calls < 8) {
        env->wait_delays[env->wait_calls] = delay_ms;
    }
    env->wait_calls++;
    env->now_ms += (int64_t)delay_ms;

    if (env->manual_interrupt_on_wait > 0 && env->wait_calls == env->manual_interrupt_on_wait) {
        nk_automode_on_manual_curtain_action(env->manual_interrupt_is_close,
                                             env->manual_interrupt_is_close ? 0 : 100);
        return false;
    }
    return true;
}

static nk_automode_curtain_conn fake_get_conn(void *ud) {
    return ((fake_env *)ud)->curtain_conn;
}

static nk_automode_exec_result fake_open_quiet(void *ud) {
    fake_env *env = (fake_env *)ud;
    int idx = env->open_calls++;
    if (idx < env->open_result_count) {
        return env->open_results[idx];
    }
    return NK_AUTOMODE_EXEC_CONFIRMED;
}

static nk_automode_exec_result fake_close(void *ud) {
    fake_env *env = (fake_env *)ud;
    int idx = env->close_calls++;
    if (idx < env->close_result_count) {
        return env->close_results[idx];
    }
    return NK_AUTOMODE_EXEC_CONFIRMED;
}

static bool fake_can_exact_alarm(void *ud) {
    return ((fake_env *)ud)->exact_alarm_allowed;
}

static bool fake_sched_alarm(int schedule_id, int64_t at_ms, const char *title, const char *body,
                             void *ud) {
    (void)schedule_id;
    (void)title;
    (void)body;
    fake_env *env = (fake_env *)ud;
    env->alarm_sched_calls++;
    env->last_alarm_ms = at_ms;
    return env->exact_alarm_allowed;
}

static bool fake_sched_curtain(int schedule_id, int64_t at_ms, const char *title, const char *body,
                               void *ud) {
    (void)schedule_id;
    (void)title;
    (void)body;
    fake_env *env = (fake_env *)ud;
    env->curtain_sched_calls++;
    env->last_curtain_open_ms = at_ms;
    return true;
}

static void fake_cancel(int schedule_id, void *ud) {
    fake_env *env = (fake_env *)ud;
    env->cancel_calls++;
    env->last_cancelled_id = schedule_id;
}

static void fake_post_notice(int kind, int notice_id, const char *title, const char *body,
                             void *ud) {
    fake_env *env = (fake_env *)ud;
    env->notice_calls++;
    env->last_notice_kind = kind;
    env->last_notice_id = notice_id;
    (void)snprintf(env->last_notice_title, sizeof(env->last_notice_title), "%s",
                   title != NULL ? title : "");
    (void)snprintf(env->last_notice_body, sizeof(env->last_notice_body), "%s",
                   body != NULL ? body : "");
}

static void install_fake_ops(void) {
    nk_automode_ops ops = {
        .now_ms = fake_now_ms,
        .to_local = fake_to_local,
        .from_local = fake_from_local,
        .wait_ms = fake_wait_ms,
        .get_curtain_conn = fake_get_conn,
        .curtain_open_quiet = fake_open_quiet,
        .curtain_close = fake_close,
        .can_schedule_exact_alarm = fake_can_exact_alarm,
        .open_exact_alarm_settings = NULL,
        .schedule_alarm = fake_sched_alarm,
        .schedule_curtain_open = fake_sched_curtain,
        .cancel_schedule = fake_cancel,
        .post_notice = fake_post_notice,
        .userdata = &s_env,
    };
    nk_automode_set_ops(&ops);
}

void setUp(void) {
    memset(&s_env, 0, sizeof(s_env));
    s_env.curtain_conn = NK_AUTOMODE_CONN_CONNECTED;
    s_env.exact_alarm_allowed = true;
    /* 2026-12-04（金）22:00:00 を基準時刻にする */
    set_clock(2026, 12, 4, 22, 0, 0);

    const char *key = "automode_unit_test_key";
    TEST_ASSERT_EQUAL_INT(0, nk_db_open(":memory:", key, (int)strlen(key)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_curtain_init());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_init());
    install_fake_ops();
}

void tearDown(void) {
    nk_automode_deinit();
    nk_curtain_deinit();
    nk_db_close();
}

/* ---------------------------------------------------------------- テストケース */

/* 1. 初期値はオフであり、オフの間は一切自動動作しない（PRD 4.5 / 3章） */
static void test_initial_state_is_off_and_does_not_act(void) {
    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);

    TEST_ASSERT_FALSE(snap.enabled);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_OFF, snap.state);
    TEST_ASSERT_EQUAL_INT(6, snap.config.weekday_alarm_hour);
    TEST_ASSERT_EQUAL_INT(30, snap.config.weekday_alarm_min);
    TEST_ASSERT_EQUAL_INT(8, snap.config.weekend_alarm_hour);
    TEST_ASSERT_EQUAL_INT(0, snap.config.weekend_alarm_min);
    TEST_ASSERT_EQUAL_INT(10, snap.config.open_lead_min);

    /* オフ状態で各トリガーを呼んでもカーテンは動かない */
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_sleep_start());
    set_clock(2026, 12, 7, 6, 10, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_wake_up());
    TEST_ASSERT_EQUAL_INT(0, s_env.open_calls);
    TEST_ASSERT_EQUAL_INT(0, s_env.close_calls);
}

/* 2. 有効化画面（BR-03）が 4 項目を実際の時刻で生成すること */
static void test_br03_explanation_uses_actual_times(void) {
    nk_automode_config cfg;
    nk_automode_default_config(&cfg);
    nk_automode_explanation expl;
    nk_automode_format_explanation(&cfg, &expl);

    TEST_ASSERT_NOT_NULL(strstr(expl.item1, "平日 6:30"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item1, "休日 8:00"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item2, "10 分前"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item2, "平日 6:20"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item2, "休日 7:50"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item3, "おやすみ"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item4, "起きた"));
    TEST_ASSERT_NOT_NULL(strstr(expl.notice, "自動で設定に反映することはありません"));

    /* 時刻と前倒しを変更（日付またぎ 0:05 - 15分 = 23:50 も確認） */
    cfg.weekday_alarm_hour = 7;
    cfg.weekday_alarm_min = 15;
    cfg.weekend_alarm_hour = 0;
    cfg.weekend_alarm_min = 5;
    cfg.open_lead_min = 15;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_set_config(&cfg));

    nk_automode_format_explanation(&cfg, &expl);
    TEST_ASSERT_NOT_NULL(strstr(expl.item1, "平日 7:15"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item1, "休日 0:05"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item2, "15 分前"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item2, "平日 7:00"));
    TEST_ASSERT_NOT_NULL(strstr(expl.item2, "休日 23:50"));

    /* 休日オフ */
    cfg.weekend_alarm_enabled = false;
    nk_automode_format_explanation(&cfg, &expl);
    TEST_ASSERT_NOT_NULL(strstr(expl.item1, "休日 オフ"));

    /* 範囲外の前倒し（5〜30分外）は拒否される */
    cfg.open_lead_min = 4;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_automode_set_config(&cfg));
    cfg.open_lead_min = 31;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_automode_set_config(&cfg));
}

/* 3. 前提不足（カーテン未接続・正確なアラーム許可なし）では有効化できない */
static void test_prerequisites_block_enable(void) {
    nk_automode_pause_reason missing = NK_AUTOMODE_PAUSE_NONE;

    s_env.curtain_conn = NK_AUTOMODE_CONN_DISCONNECTED;
    TEST_ASSERT_FALSE(nk_automode_check_prerequisites(&missing));
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED, missing);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_PERMISSION_REQUIRED, nk_automode_enable());

    s_env.curtain_conn = NK_AUTOMODE_CONN_CONNECTED;
    s_env.exact_alarm_allowed = false;
    TEST_ASSERT_FALSE(nk_automode_check_prerequisites(&missing));
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSE_NO_EXACT_ALARM, missing);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_PERMISSION_REQUIRED, nk_automode_enable());

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_FALSE(snap.enabled);
}

/* 4. 時刻差し替え：平日・休日の次回アラームとカーテン静音開け時刻の判断 */
static void test_schedule_calculation_weekday_and_weekend(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* 金曜 22:00 -> 翌朝は土曜（休日）：7:50 カーテン開け・8:00 アラーム */
    nk_automode_next_plan plan;
    nk_automode_compute_next_plan(&plan);
    TEST_ASSERT_TRUE(plan.has_alarm);
    TEST_ASSERT_TRUE(plan.has_curtain_open);
    TEST_ASSERT_EQUAL_INT(6, plan.alarm_local.wday); /* 土 */
    TEST_ASSERT_EQUAL_INT(8, plan.alarm_local.hour);
    TEST_ASSERT_EQUAL_INT(0, plan.alarm_local.min);
    TEST_ASSERT_EQUAL_INT(7, plan.curtain_open_local.hour);
    TEST_ASSERT_EQUAL_INT(50, plan.curtain_open_local.min);
    TEST_ASSERT_NOT_NULL(strstr(plan.summary, "あす（土） 7:50 カーテンを開ける・8:00 アラーム"));

    /* 日曜 22:00 -> 翌朝は月曜（平日）：6:20 カーテン開け・6:30 アラーム */
    set_clock(2026, 12, 6, 22, 0, 0);
    nk_automode_compute_next_plan(&plan);
    TEST_ASSERT_EQUAL_INT(1, plan.alarm_local.wday); /* 月 */
    TEST_ASSERT_EQUAL_INT(6, plan.alarm_local.hour);
    TEST_ASSERT_EQUAL_INT(30, plan.alarm_local.min);
    TEST_ASSERT_EQUAL_INT(6, plan.curtain_open_local.hour);
    TEST_ASSERT_EQUAL_INT(20, plan.curtain_open_local.min);

    /* 月曜 6:10 -> 今日の朝 6:20 開け・6:30 アラーム */
    set_clock(2026, 12, 7, 6, 10, 0);
    nk_automode_compute_next_plan(&plan);
    TEST_ASSERT_EQUAL_INT(7, plan.alarm_local.mday);
    TEST_ASSERT_EQUAL_INT(6, plan.curtain_open_local.hour);
    TEST_ASSERT_EQUAL_INT(20, plan.curtain_open_local.min);
    TEST_ASSERT_NOT_NULL(strstr(plan.summary, "今日 6:20"));

    /* 月曜 6:25（開け時刻は過ぎたがアラーム前）-> アラームは今日 6:30、次の開けは火曜 6:20 */
    set_clock(2026, 12, 7, 6, 25, 0);
    nk_automode_compute_next_plan(&plan);
    TEST_ASSERT_EQUAL_INT(7, plan.alarm_local.mday);
    TEST_ASSERT_EQUAL_INT(8, plan.curtain_open_local.mday);
}

/* 5. 動作 2（アラーム 10 分前静音開け）と動作 3（「おやすみ」で閉める）と記録・通知 */
static void test_action2_quiet_open_and_action3_sleep_close(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* 夜 23:00 に「おやすみ」開始 -> カーテンを閉める */
    set_clock(2026, 12, 6, 23, 0, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_sleep_start());
    TEST_ASSERT_EQUAL_INT(1, s_env.close_calls);

    /* 翌朝（月）6:20 -> アラーム 10 分前の静音開け */
    set_clock(2026, 12, 7, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);
    TEST_ASSERT_EQUAL_INT(1, s_env.notice_calls);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_NOTICE_AUTOMODE, s_env.last_notice_kind);

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_TRUE(snap.log_count >= 2);
    TEST_ASSERT_NOT_NULL(strstr(snap.logs[0].message, "自動で開けました（確認済み）"));
    TEST_ASSERT_NOT_NULL(strstr(snap.logs[0].when_text, "今朝 6:20"));
    TEST_ASSERT_NOT_NULL(strstr(snap.logs[1].message, "おやすみで閉めました（確認済み）"));
    TEST_ASSERT_NOT_NULL(strstr(snap.logs[1].when_text, "昨夜 23:00"));
}

/* 6. 動作 4：アラームより前に「起きた」を押したらその時点で開け、アラーム後なら開けない */
static void test_action4_wake_up_before_and_after_alarm(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* 月曜 6:10（アラーム 6:30 より前）に「起きた」-> 開ける */
    set_clock(2026, 12, 7, 6, 10, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_wake_up());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);

    /* その 10 分後 6:20 に予定トリガーが来ても、今朝は開け済みなので二度開けしない */
    set_clock(2026, 12, 7, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);

    /* 翌日（火）6:40（アラーム 6:30 より後）に「起きた」-> 動作 4 の対象外なので開けない */
    set_clock(2026, 12, 8, 6, 40, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_wake_up());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);
}

/* 7. 自動で開けたあとに手動で閉めたら、その朝は開け直さない（翌朝は開ける） */
static void test_manual_close_after_auto_open_never_reopens_same_morning(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* 月曜 6:20 自動で開ける */
    set_clock(2026, 12, 7, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);

    /* 月曜 6:22 ユーザーが手動で閉める */
    set_clock(2026, 12, 7, 6, 22, 0);
    nk_automode_on_manual_curtain_action(true, 0);

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_EQUAL_INT(20261207, snap.suppressed_open_day);

    /* 同じ朝 6:25 に「起きた」や再発火が来ても絶対に開け直さない */
    set_clock(2026, 12, 7, 6, 25, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_wake_up());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);

    /* 再起動（DB からの復元）後も、同じ朝は開け直さない */
    nk_automode_deinit();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_init());
    install_fake_ops();
    set_clock(2026, 12, 7, 6, 28, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_wake_up());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);

    /* 翌朝（火曜 6:20）になれば、再び自動で開ける */
    set_clock(2026, 12, 8, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(2, s_env.open_calls);
}

/* 8. 「次の 1 回だけスキップ」→ 翌朝は開けない、その次の朝は開ける（TM-04 No.11） */
static void test_skip_next_open_skips_once_and_resumes(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* 日曜 22:00 にスキップ設定（翌朝 月曜 2026-12-07 が対象） */
    set_clock(2026, 12, 6, 22, 0, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_skip_next_open());

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_TRUE(snap.skip_next_open);
    TEST_ASSERT_EQUAL_INT(20261207, snap.skip_target_day);
    TEST_ASSERT_TRUE(snap.next_plan.curtain_open_skipped);
    TEST_ASSERT_NOT_NULL(strstr(snap.next_plan.summary, "スキップ"));

    /* 翌朝（月）6:20 -> 開けない。スキップが消化される */
    set_clock(2026, 12, 7, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(0, s_env.open_calls);

    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_FALSE(snap.skip_next_open);

    /* 翌朝（月）6:30 のアラームは通常どおり発火する */
    set_clock(2026, 12, 7, 6, 30, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_alarm());

    /* その次の朝（火）6:20 -> 自動で開ける */
    set_clock(2026, 12, 8, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);

    /* スキップ取り消しの検証 */
    set_clock(2026, 12, 8, 22, 0, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_skip_next_open());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_cancel_skip());
    set_clock(2026, 12, 9, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(2, s_env.open_calls);
}

/* 9. 再試行（15 秒後・60 秒後）で 3 回目成功・3 回失敗で一時停止＆通知・未確認扱い */
static void test_retry_15s_60s_and_unconfirmed_and_failure_pause(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* ケース A: 1回目・2回目失敗、3回目成功（TM-04 No.6） */
    s_env.open_results[0] = NK_AUTOMODE_EXEC_FAILED_DEVICE;
    s_env.open_results[1] = NK_AUTOMODE_EXEC_FAILED_NETWORK;
    s_env.open_results[2] = NK_AUTOMODE_EXEC_CONFIRMED;
    s_env.open_result_count = 3;

    set_clock(2026, 12, 7, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(3, s_env.open_calls);
    TEST_ASSERT_EQUAL_INT(2, s_env.wait_calls);
    TEST_ASSERT_EQUAL_INT(15000, s_env.wait_delays[0]);
    TEST_ASSERT_EQUAL_INT(60000, s_env.wait_delays[1]);

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_ACTIVE, snap.state);
    TEST_ASSERT_TRUE(snap.logs[0].confirmed);

    /* ケース B: 翌朝 未確認（命令到達・確認不可）-> 成功（確認済み）と表示しない */
    s_env.open_calls = 0;
    s_env.wait_calls = 0;
    s_env.notice_calls = 0;
    s_env.open_results[0] = NK_AUTOMODE_EXEC_UNCONFIRMED;
    s_env.open_result_count = 1;

    set_clock(2026, 12, 8, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);
    TEST_ASSERT_EQUAL_INT(1, s_env.notice_calls);
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_FALSE(snap.logs[0].confirmed);
    TEST_ASSERT_TRUE(snap.logs[0].is_error);
    TEST_ASSERT_NOT_NULL(strstr(snap.logs[0].message, "確認できませんでした"));

    /* ケース C: 3 回すべて失敗 -> 通知し、勝手にオフにせず一時停止中へ */
    s_env.open_calls = 0;
    s_env.wait_calls = 0;
    s_env.notice_calls = 0;
    s_env.open_results[0] = NK_AUTOMODE_EXEC_FAILED_DEVICE;
    s_env.open_results[1] = NK_AUTOMODE_EXEC_FAILED_DEVICE;
    s_env.open_results[2] = NK_AUTOMODE_EXEC_FAILED_DEVICE;
    s_env.open_result_count = 3;

    set_clock(2026, 12, 9, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_automode_on_scheduled_curtain_open());
    TEST_ASSERT_EQUAL_INT(3, s_env.open_calls);
    TEST_ASSERT_EQUAL_INT(2, s_env.wait_calls);
    TEST_ASSERT_EQUAL_INT(15000, s_env.wait_delays[0]);
    TEST_ASSERT_EQUAL_INT(60000, s_env.wait_delays[1]);
    TEST_ASSERT_TRUE(s_env.notice_calls >= 1);

    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_TRUE(snap.enabled); /* 勝手にオフにしない */
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSED, snap.state);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSE_CURTAIN_OFFLINE, snap.pause_reason);
    TEST_ASSERT_NOT_EQUAL('\0', snap.pause_reason_text[0]);
    TEST_ASSERT_NOT_EQUAL('\0', snap.pause_fix_text[0]);
}

/* 10. 手動操作は実行中の再試行を即座に取り消す */
static void test_manual_action_cancels_retry(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    s_env.open_results[0] = NK_AUTOMODE_EXEC_FAILED_NETWORK;
    s_env.open_results[1] = NK_AUTOMODE_EXEC_CONFIRMED;
    s_env.open_result_count = 2;
    s_env.manual_interrupt_on_wait = 1;
    s_env.manual_interrupt_is_close = true;

    set_clock(2026, 12, 7, 6, 20, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_curtain_open());

    /* 1 回目の失敗後の 15 秒待機中に手動操作が割り込み、2 回目は実行されない */
    TEST_ASSERT_EQUAL_INT(1, s_env.open_calls);
    TEST_ASSERT_EQUAL_INT(1, s_env.wait_calls);

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_EXEC_CANCELLED, snap.last_curtain_result);
    TEST_ASSERT_EQUAL_INT(20261207, snap.suppressed_open_day);
}

/* 11. 一時停止の理由・重複通知なし・原因解消で自動復帰・アラームはカーテンに左右されない */
static void test_pause_resume_and_alarm_independence(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    /* カーテン未接続 -> 一時停止（1 回だけ通知）。アラーム予約は継続 */
    s_env.notice_calls = 0;
    s_env.alarm_sched_calls = 0;
    s_env.curtain_conn = NK_AUTOMODE_CONN_DISCONNECTED;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_refresh_readiness());

    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_TRUE(snap.enabled);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSED, snap.state);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSE_CURTAIN_DISCONNECTED, snap.pause_reason);
    TEST_ASSERT_EQUAL_INT(1, s_env.notice_calls);
    TEST_ASSERT_TRUE(s_env.alarm_sched_calls >= 1); /* アラームは必ずセットされ続ける */

    /* 同じ一時停止中に再度確認しても通知は重複しない */
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_refresh_readiness());
    TEST_ASSERT_EQUAL_INT(1, s_env.notice_calls);

    /* カーテン未接続のままでも、アラーム時刻到来は正常処理され翌朝分が予約される */
    set_clock(2026, 12, 5, 8, 0, 0);
    int before_alarm_sched = s_env.alarm_sched_calls;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_on_scheduled_alarm());
    TEST_ASSERT_TRUE(s_env.alarm_sched_calls > before_alarm_sched);

    /* カーテン再接続 -> 自動で有効状態へ復帰 */
    s_env.curtain_conn = NK_AUTOMODE_CONN_CONNECTED;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_refresh_readiness());
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_ACTIVE, snap.state);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSE_NONE, snap.pause_reason);

    /* 正確なアラーム許可を失う -> 一時停止理由が NO_EXACT_ALARM */
    s_env.notice_calls = 0;
    s_env.exact_alarm_allowed = false;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_refresh_readiness());
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_TRUE(snap.enabled);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSED, snap.state);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_PAUSE_NO_EXACT_ALARM, snap.pause_reason);
    TEST_ASSERT_EQUAL_INT(1, s_env.notice_calls);
}

/* 12. 通知のボタン（nk_on_notification_action）によるスキップと停止 */
static void test_notification_action_skip_and_stop(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());

    nk_on_notification_action(NK_AUTOMODE_ACT_SKIP, NK_AUTOMODE_NOTICE_ID_RESULT);
    nk_automode_snapshot snap;
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_TRUE(snap.enabled);
    TEST_ASSERT_TRUE(snap.skip_next_open);

    int cancel_before = s_env.cancel_calls;
    nk_on_notification_action(NK_AUTOMODE_ACT_OFF, NK_AUTOMODE_NOTICE_ID_RESULT);
    nk_automode_get_snapshot(&snap);
    TEST_ASSERT_FALSE(snap.enabled);
    TEST_ASSERT_EQUAL_INT(NK_AUTOMODE_OFF, snap.state);
    TEST_ASSERT_FALSE(snap.skip_next_open);
    TEST_ASSERT_TRUE(s_env.cancel_calls > cancel_before);
    TEST_ASSERT_FALSE(nk_curtain_is_manual_schedule_suppressed());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_initial_state_is_off_and_does_not_act);
    RUN_TEST(test_br03_explanation_uses_actual_times);
    RUN_TEST(test_prerequisites_block_enable);
    RUN_TEST(test_schedule_calculation_weekday_and_weekend);
    RUN_TEST(test_action2_quiet_open_and_action3_sleep_close);
    RUN_TEST(test_action4_wake_up_before_and_after_alarm);
    RUN_TEST(test_manual_close_after_auto_open_never_reopens_same_morning);
    RUN_TEST(test_skip_next_open_skips_once_and_resumes);
    RUN_TEST(test_retry_15s_60s_and_unconfirmed_and_failure_pause);
    RUN_TEST(test_manual_action_cancels_retry);
    RUN_TEST(test_pause_resume_and_alarm_independence);
    RUN_TEST(test_notification_action_skip_and_stop);
    return UNITY_END();
}
