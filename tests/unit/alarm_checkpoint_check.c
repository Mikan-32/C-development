#include "alarm_control.h"
#include "unity.h"

#include <stddef.h>

static nk_alarm_control s_source;
static nk_alarm_control s_restored;
static int s_stop_calls;
static int s_snooze_calls;
static bool s_stop_ok;
static bool s_cancel_wait;

void setUp(void);
void tearDown(void);

// 停止依頼の回数と、待機予約の取り消し指定を記録する。
static bool stop_alarm(int id, bool cancel_wait, void *userdata) {
    (void)userdata;

    TEST_ASSERT_EQUAL_INT(80001, id);
    ++s_stop_calls;
    s_cancel_wait = cancel_wait;
    return s_stop_ok;
}

// 実際の予約の代わりに、再予約の呼び出し回数を記録する。
static bool snooze_alarm(int id, int64_t at_ms, bool allowed, void *userdata) {
    (void)at_ms;
    (void)allowed;
    (void)userdata;

    TEST_ASSERT_EQUAL_INT(80001, id);
    ++s_snooze_calls;
    return true;
}

// 各テストで独立した制御と、成功する停止処理を用意する。
void setUp(void) {
    s_source = (nk_alarm_control){0};
    s_restored = (nk_alarm_control){0};
    s_stop_calls = 0;
    s_snooze_calls = 0;
    s_stop_ok = true;
    s_cancel_wait = false;
}

// Unityが各テストの後に呼ぶ。解放する資源はない。
void tearDown(void) {
}

// 保存先とは別に、復元時に再接続する操作先を作る。
static nk_alarm_control_ops test_ops(void) {
    return (nk_alarm_control_ops){.stop = stop_alarm, .snooze = snooze_alarm};
}

// 1回使用済みで、UTC1300000ミリ秒に再鳴動する保存値を作る。
static nk_alarm_checkpoint saved_wait(void) {
    nk_alarm_control_ops ops = test_ops();
    nk_alarm_checkpoint checkpoint = {0};

    TEST_ASSERT_TRUE(nk_alarm_control_start(&s_source, 80001, 3, 5, 1000, &ops, NULL));
    TEST_ASSERT_TRUE(nk_alarm_control_snooze(&s_source, 1000000, 2000));
    TEST_ASSERT_TRUE(nk_alarm_control_export(&s_source, 1000000, 2000, &checkpoint));
    TEST_ASSERT_EQUAL_INT64(1300000, checkpoint.deadline_utc_ms);

    return checkpoint;
}

// 新しい経過時間へ期限を移し、使用回数と停止操作を引き継ぐことを確認する。
static void test_restores_wait_on_new_clock(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 1060000, 500, &ops, NULL));

    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, s_restored.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, s_restored.timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(3, s_restored.timer.alarm.max_count);
    TEST_ASSERT_EQUAL_INT64(240500, s_restored.timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);

    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_restored));
    TEST_ASSERT_TRUE(s_cancel_wait);
}

// 復元しても回数を初期化せず、残り2回だけスヌーズできることを確認する。
static void test_restored_count_still_limits_snooze(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 1300000, 500, &ops, NULL));

    int64_t utc_ms = 1300000;
    int64_t elapsed_ms = 500;

    for (int used = 2; used <= 3; ++used) {
        TEST_ASSERT_TRUE(nk_alarm_control_snooze(&s_restored, utc_ms, elapsed_ms));
        TEST_ASSERT_EQUAL_INT(used, s_restored.timer.alarm.used_count);

        utc_ms += 300000;
        elapsed_ms += 300000;

        bool changed = false;
        TEST_ASSERT_TRUE(nk_alarm_control_update(&s_restored, elapsed_ms, &changed));
        TEST_ASSERT_TRUE(changed);
    }

    TEST_ASSERT_FALSE(nk_alarm_control_can_snooze(&s_restored, elapsed_ms));
    TEST_ASSERT_FALSE(nk_alarm_control_snooze(&s_restored, utc_ms, elapsed_ms));
    TEST_ASSERT_EQUAL_INT(3, s_snooze_calls);
}

// 2分遅れて復元した場合、鳴動できる時間を残り8分にすることを確認する。
static void test_late_restore_does_not_extend_timeout(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 1420000, 500, &ops, NULL));

    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_restored.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(480500, s_restored.timer.deadline_ms);

    bool changed = false;

    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_restored, 480499, &changed));
    TEST_ASSERT_FALSE(changed);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);

    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_restored, 480500, &changed));
    TEST_ASSERT_TRUE(changed);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_restored.timer.alarm.state);
}

// 期限切れは直ちに停止を依頼し、停止失敗後も再試行できることを確認する。
static void test_expired_restore_retries_failed_stop(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 1900000, 0, &ops, NULL));

    TEST_ASSERT_EQUAL_INT64(0, s_restored.timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);

    s_stop_ok = false;
    bool changed = false;

    TEST_ASSERT_FALSE(nk_alarm_control_update(&s_restored, 0, &changed));
    TEST_ASSERT_TRUE(s_restored.stop_failed);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_restored.timer.alarm.state);

    s_stop_ok = true;

    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_restored, 1000, &changed));
    TEST_ASSERT_TRUE(changed);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_restored.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT(2, s_stop_calls);
}

// 鳴動中の復元でも、保存前に経過した時間を引き継ぐことを確認する。
static void test_restores_remaining_ring_time(void) {
    nk_alarm_control_ops ops = test_ops();
    nk_alarm_checkpoint checkpoint;

    TEST_ASSERT_TRUE(nk_alarm_control_start(&s_source, 80001, 3, 5, 1000, &ops, NULL));
    TEST_ASSERT_TRUE(nk_alarm_control_export(&s_source, 2000000, 61000, &checkpoint));
    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 2120000, 100, &ops, NULL));

    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_restored.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(420100, s_restored.timer.deadline_ms);
}

// 停止状態を保存・復元しても、再び鳴動を開始しないことを確認する。
static void test_stopped_checkpoint_does_not_restart(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_stop(&s_source));
    TEST_ASSERT_TRUE(nk_alarm_control_export(&s_source, 1000000, 2000, &checkpoint));
    TEST_ASSERT_EQUAL_INT64(0, checkpoint.deadline_utc_ms);

    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 1060000, 0, &ops, NULL));

    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_restored.timer.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, s_restored.timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_stop_calls);
}

// 確認が遅れた期限を書き出す場合も、期限を現在時刻へ延長しないことを確認する。
static void test_export_keeps_past_deadline(void) {
    nk_alarm_control_ops ops = test_ops();
    nk_alarm_checkpoint checkpoint;

    TEST_ASSERT_TRUE(nk_alarm_control_start(&s_source, 80001, 3, 5, 1000, &ops, NULL));
    TEST_ASSERT_TRUE(nk_alarm_control_export(&s_source, 2000000, 601100, &checkpoint));
    TEST_ASSERT_EQUAL_INT64(1999900, checkpoint.deadline_utc_ms);

    TEST_ASSERT_FALSE(nk_alarm_control_export(&s_source, 50, 601100, &checkpoint));
    TEST_ASSERT_EQUAL_INT64(1999900, checkpoint.deadline_utc_ms);

    TEST_ASSERT_TRUE(nk_alarm_control_restore(&s_restored, &checkpoint, 2000000, 0, &ops, NULL));

    bool changed = false;
    TEST_ASSERT_TRUE(nk_alarm_control_update(&s_restored, 0, &changed));
    TEST_ASSERT_TRUE(changed);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_restored.timer.alarm.state);
}

// 不正な保存値や時計の逆行では、復元先を変更しないことを確認する。
static void test_invalid_records_preserve_target(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();
    s_restored.alarm_id = 55;

    nk_alarm_checkpoint bad = checkpoint;
    bad.version = 2;
    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, &bad, 1060000, 500, &ops, NULL));

    bad = checkpoint;
    bad.used_count = 4;
    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, &bad, 1060000, 500, &ops, NULL));

    bad = checkpoint;
    bad.used_count = 0;
    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, &bad, 1060000, 500, &ops, NULL));

    bad = checkpoint;
    bad.deadline_utc_ms = 1300001;
    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, &bad, 1060000, 500, &ops, NULL));

    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, &checkpoint, 999999, 500, &ops, NULL));
    TEST_ASSERT_FALSE(
        nk_alarm_control_restore(&s_restored, &checkpoint, 1060000, INT64_MAX, &ops, NULL));
    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, NULL, 1060000, 500, &ops, NULL));

    TEST_ASSERT_EQUAL_INT(55, s_restored.alarm_id);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_restored.timer.alarm.state);
}

// 動作中の上書きと桁あふれを拒否し、変更前の値を保持することを確認する。
static void test_live_target_and_export_overflow_are_rejected(void) {
    nk_alarm_checkpoint checkpoint = saved_wait();
    nk_alarm_control_ops ops = test_ops();

    TEST_ASSERT_TRUE(nk_alarm_control_start(&s_restored, 80001, 3, 5, 0, &ops, NULL));
    TEST_ASSERT_FALSE(nk_alarm_control_restore(&s_restored, &checkpoint, 1060000, 500, &ops, NULL));
    TEST_ASSERT_EQUAL_INT64(600000, s_restored.timer.deadline_ms);

    nk_alarm_checkpoint marker = {.version = 99};

    TEST_ASSERT_FALSE(nk_alarm_control_export(&s_source, INT64_MAX, 2000, &marker));
    TEST_ASSERT_FALSE(nk_alarm_control_export(&s_source, 1000000, 1999, &marker));
    TEST_ASSERT_EQUAL_INT(99, marker.version);
}

// 保存値の検証と、復元後の回数・期限・再試行を確認する。
int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_restores_wait_on_new_clock);
    RUN_TEST(test_restored_count_still_limits_snooze);
    RUN_TEST(test_late_restore_does_not_extend_timeout);
    RUN_TEST(test_expired_restore_retries_failed_stop);
    RUN_TEST(test_restores_remaining_ring_time);
    RUN_TEST(test_stopped_checkpoint_does_not_restart);
    RUN_TEST(test_export_keeps_past_deadline);
    RUN_TEST(test_invalid_records_preserve_target);
    RUN_TEST(test_live_target_and_export_overflow_are_rejected);

    return UNITY_END();
}
