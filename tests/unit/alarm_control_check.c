#include "alarm_control.h"
#include "unity.h"

#include <stddef.h>

// 各テストの前に、制御と模擬操作の結果を初期化する。
void setUp(void);

// 各テストの後に呼ばれる。外部資源は使用していない。
void tearDown(void);

static nk_alarm_control s_control;

static struct {
    bool stop_ok;
    bool snooze_ok;
    int stop_calls;
    int snooze_calls;
    int stop_id;
    int snooze_id;
    bool cancel_snooze;
    bool snooze_allowed;
    int64_t at_utc_ms;
} s_backend;

// 停止先へ渡されたIDと、スヌーズ予約の取消指定を記録する。
static bool fake_stop(int id, bool cancel_snooze, void *userdata) {
    (void)userdata;
    s_backend.stop_calls++;
    s_backend.stop_id = id;
    s_backend.cancel_snooze = cancel_snooze;
    return s_backend.stop_ok;
}

// 再予約先へ渡された時刻と、次回のスヌーズ可否を記録する。
static bool fake_snooze(int id, int64_t at_utc_ms, bool snooze_allowed, void *userdata) {
    (void)userdata;
    s_backend.snooze_calls++;
    s_backend.snooze_id = id;
    s_backend.at_utc_ms = at_utc_ms;
    s_backend.snooze_allowed = snooze_allowed;
    return s_backend.snooze_ok;
}

// テスト用の操作先をまとめる。
static nk_alarm_control_ops make_ops(void) {
    nk_alarm_control_ops ops = {.stop = fake_stop, .snooze = fake_snooze};

    return ops;
}

// 経過時間1000ミリ秒から、5分スヌーズのアラームを開始する。
static void start_control(int id, int max_count) {
    nk_alarm_control_ops ops = make_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_start(&s_control, id, max_count, 5, 1000, &ops, NULL));
}

// 各テストを、停止済み・操作成功の条件から始める。
void setUp(void) {
    s_control = (nk_alarm_control){0};
    s_backend.stop_ok = true;
    s_backend.snooze_ok = true;
    s_backend.stop_calls = 0;
    s_backend.snooze_calls = 0;
    s_backend.stop_id = 0;
    s_backend.snooze_id = 0;
    s_backend.cancel_snooze = false;
    s_backend.snooze_allowed = false;
    s_backend.at_utc_ms = 0;
}

// テストで作成した外部資源がないため、後処理は不要。
void tearDown(void) {
}

// 停止成功後に状態が変わり、停止済みへの再操作で依頼を重複させない。
static void test_manual_stop_commits_after_success(void) {
    start_control(80001, 3);

    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_control));
    TEST_ASSERT_EQUAL_INT(1, s_backend.stop_calls);
    TEST_ASSERT_EQUAL_INT(80001, s_backend.stop_id);
    TEST_ASSERT_FALSE(s_backend.cancel_snooze);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_control.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(0, s_control.timer.deadline_ms);

    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_control));
    TEST_ASSERT_EQUAL_INT(1, s_backend.stop_calls);
}

// 停止失敗では鳴動状態を保持し、成功した再操作で失敗表示を解除する。
static void test_failed_stop_can_be_retried(void) {
    start_control(201, 3);
    s_backend.stop_ok = false;

    TEST_ASSERT_FALSE(nk_alarm_control_stop(&s_control));
    TEST_ASSERT_TRUE(s_control.stop_failed);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_control.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(601000, s_control.timer.deadline_ms);

    bool changed = true;
    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_control, 2000, &changed));
    TEST_ASSERT_FALSE(changed);
    TEST_ASSERT_TRUE(s_control.stop_failed);

    s_backend.stop_ok = true;

    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_control));
    TEST_ASSERT_EQUAL_INT(2, s_backend.stop_calls);
    TEST_ASSERT_EQUAL_INT(201, s_backend.stop_id);
    TEST_ASSERT_FALSE(s_control.stop_failed);
}

// スヌーズ失敗では回数を消費せず、再予約成功後に確定する。
static void test_snooze_count_changes_only_after_success(void) {
    start_control(80001, 3);
    s_backend.snooze_ok = false;

    TEST_ASSERT_FALSE(nk_alarm_control_snooze(&s_control, INT64_C(1000000000), 2000));

    TEST_ASSERT_TRUE(s_control.snooze_failed);
    TEST_ASSERT_EQUAL_INT(0, s_control.timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_control.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(601000, s_control.timer.deadline_ms);

    s_backend.snooze_ok = true;

    TEST_ASSERT_TRUE(nk_alarm_control_snooze(&s_control, INT64_C(1000000000), 2000));

    TEST_ASSERT_FALSE(s_control.snooze_failed);
    TEST_ASSERT_EQUAL_INT(1, s_control.timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, s_control.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(302000, s_control.timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1000300000), s_backend.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(80001, s_backend.snooze_id);
}

// 上限回数を使い切った次の鳴動では、スヌーズを許可しない。
static void test_snooze_limit_is_preserved_across_rings(void) {
    start_control(80001, 3);

    int64_t now_ms = 2000;
    int64_t utc_ms = INT64_C(1000000000);

    for (int count = 1; count <= 3; count++) {
        TEST_ASSERT_TRUE(nk_alarm_control_can_snooze(&s_control, now_ms));
        TEST_ASSERT_TRUE(nk_alarm_control_snooze(&s_control, utc_ms, now_ms));

        TEST_ASSERT_EQUAL_INT(count, s_control.timer.alarm.used_count);
        TEST_ASSERT_EQUAL_INT(count < 3, s_backend.snooze_allowed);

        now_ms += INT64_C(300000);
        utc_ms += INT64_C(300000);

        bool changed = false;
        TEST_ASSERT_TRUE(nk_alarm_control_update(&s_control, now_ms, &changed));
        TEST_ASSERT_TRUE(changed);
        TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_control.timer.alarm.state);
    }

    TEST_ASSERT_FALSE(nk_alarm_control_can_snooze(&s_control, now_ms));
    TEST_ASSERT_FALSE(nk_alarm_control_snooze(&s_control, utc_ms, now_ms));
    TEST_ASSERT_EQUAL_INT(3, s_backend.snooze_calls);
}

// スヌーズ待ちの停止では、保留している予約の取消も依頼する。
static void test_stopping_snooze_requests_cancellation(void) {
    start_control(80001, 3);

    TEST_ASSERT_TRUE(nk_alarm_control_snooze(&s_control, INT64_C(1000000000), 2000));
    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_control));

    TEST_ASSERT_TRUE(s_backend.cancel_snooze);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_control.timer.alarm.state);
}

// 10分の境界で停止を依頼し、失敗後は1秒間隔で再試行する。
static void test_timeout_failure_retries_after_one_second(void) {
    start_control(80001, 3);

    bool changed = true;
    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_control, 600999, &changed));
    TEST_ASSERT_FALSE(changed);
    TEST_ASSERT_EQUAL_INT(0, s_backend.stop_calls);

    s_backend.stop_ok = false;

    TEST_ASSERT_FALSE(nk_alarm_control_update(&s_control, 601000, &changed));
    TEST_ASSERT_FALSE(changed);
    TEST_ASSERT_TRUE(s_control.stop_failed);
    TEST_ASSERT_EQUAL_INT(1, s_backend.stop_calls);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_control.timer.alarm.state);

    TEST_ASSERT_FALSE(nk_alarm_control_update(&s_control, 601999, &changed));
    TEST_ASSERT_EQUAL_INT(1, s_backend.stop_calls);

    s_backend.stop_ok = true;

    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_control, 602000, &changed));
    TEST_ASSERT_TRUE(changed);
    TEST_ASSERT_EQUAL_INT(2, s_backend.stop_calls);
    TEST_ASSERT_FALSE(s_backend.cancel_snooze);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_control.timer.alarm.state);
}

// 自動再試行の待ち時間中でも、手動停止はすぐに再試行できる。
static void test_manual_stop_does_not_wait_for_retry_timer(void) {
    start_control(80001, 3);
    s_backend.stop_ok = false;

    bool changed = false;
    TEST_ASSERT_FALSE(nk_alarm_control_update(&s_control, 601000, &changed));

    s_backend.stop_ok = true;

    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_control));
    TEST_ASSERT_EQUAL_INT(2, s_backend.stop_calls);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_control.timer.alarm.state);
}

// 遅れて確認しても、スヌーズ予定時刻からの10分を延長しない。
static void test_late_update_stops_without_extending_ring(void) {
    start_control(80001, 3);

    TEST_ASSERT_TRUE(nk_alarm_control_snooze(&s_control, INT64_C(1000000000), 2000));

    bool changed = false;
    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_control, 902000, &changed));

    TEST_ASSERT_TRUE(changed);
    TEST_ASSERT_EQUAL_INT(1, s_backend.stop_calls);
    TEST_ASSERT_FALSE(s_backend.cancel_snooze);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_control.timer.alarm.state);
}

// 不正な引数や時刻の逆行では、実際の停止・再予約を呼び出さない。
static void test_invalid_arguments_do_not_call_backend(void) {
    nk_alarm_control_ops ops = make_ops();

    TEST_ASSERT_FALSE(nk_alarm_control_start(&s_control, 0, 3, 5, 1000, &ops, NULL));
    TEST_ASSERT_FALSE(nk_alarm_control_start(&s_control, 80001, 6, 5, 1000, &ops, NULL));
    TEST_ASSERT_FALSE(nk_alarm_control_start(&s_control, 80001, 3, 7, 1000, &ops, NULL));
    TEST_ASSERT_FALSE(nk_alarm_control_start(&s_control, 80001, 3, 5, 1000, NULL, NULL));

    start_control(80001, 3);

    bool changed = true;
    TEST_ASSERT_FALSE(nk_alarm_control_update(&s_control, 999, &changed));
    TEST_ASSERT_FALSE(changed);
    TEST_ASSERT_FALSE(nk_alarm_control_snooze(&s_control, -1, 2000));

    TEST_ASSERT_EQUAL_INT(0, s_backend.stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_backend.snooze_calls);
    TEST_ASSERT_EQUAL_INT64(601000, s_control.timer.deadline_ms);
}

// UIやAndroidを起動せず、実行制御の判断と失敗時の動作を検証する。
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_manual_stop_commits_after_success);
    RUN_TEST(test_failed_stop_can_be_retried);
    RUN_TEST(test_snooze_count_changes_only_after_success);
    RUN_TEST(test_snooze_limit_is_preserved_across_rings);
    RUN_TEST(test_stopping_snooze_requests_cancellation);
    RUN_TEST(test_timeout_failure_retries_after_one_second);
    RUN_TEST(test_manual_stop_does_not_wait_for_retry_timer);
    RUN_TEST(test_late_update_stops_without_extending_ring);
    RUN_TEST(test_invalid_arguments_do_not_call_backend);
    return UNITY_END();
}
