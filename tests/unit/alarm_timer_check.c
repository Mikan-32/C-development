#include "alarm_timer.h"
#include "unity.h"

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

/* 鳴動開始時の設定と、ちょうど10分の停止期限を確認する。 */
static void test_start_sets_timeout(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, timer.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(3, timer.alarm.max_count);
    TEST_ASSERT_EQUAL_INT(5, timer.snooze_min);
    TEST_ASSERT_EQUAL_INT64(601000, timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT64(1000, timer.last_ms);
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 5, 15, 2000));
    TEST_ASSERT_EQUAL_INT64(601000, timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT(5, timer.snooze_min);
    TEST_ASSERT_EQUAL_INT64(1000, timer.last_ms);
    nk_alarm_timer zero = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&zero, 3, 5, 0));
    TEST_ASSERT_EQUAL_INT64(600000, zero.deadline_ms);
}

/* 自動停止の1ミリ秒前は鳴動中、期限ちょうどで停止することを確認する。 */
static void test_ten_minute_boundary(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, 600999));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, timer.alarm.state);
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, 601000));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(0, timer.deadline_ms);
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, 601001));
}

/* 5・10・15分それぞれで、予定時刻の直前・ちょうど・再鳴動後の期限を確認する。 */
static void test_all_snooze_intervals(void) {
    static const int minutes[] = {5, 10, 15};
    for (size_t i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        nk_alarm_timer timer = {0};
        TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, minutes[i], 1000));
        TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&timer, 2000));
        int64_t ring_ms = 2000 + (int64_t)minutes[i] * NK_ALARM_MINUTE_MS;
        TEST_ASSERT_EQUAL_INT64(ring_ms, timer.deadline_ms);
        TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, timer.alarm.state);
        TEST_ASSERT_EQUAL_INT(1, timer.alarm.used_count);
        TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&timer, 2001));
        TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, ring_ms - 1));
        TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, ring_ms));
        TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, timer.alarm.state);
        TEST_ASSERT_EQUAL_INT(1, timer.alarm.used_count);
        TEST_ASSERT_EQUAL_INT64(ring_ms + NK_ALARM_RING_TIMEOUT_MS, timer.deadline_ms);
        TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, ring_ms));
        TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, ring_ms + NK_ALARM_RING_TIMEOUT_MS));
        TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, timer.alarm.state);
    }
}

/* 3回の待機と再鳴動の後は、4回目の鳴動でスヌーズを受け付けない。 */
static void test_repeated_snooze_limit(void) {
    nk_alarm_timer timer = {0};
    int64_t now_ms = 1000;
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, now_ms));
    for (int i = 0; i < 3; ++i) {
        now_ms += 1000;
        TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&timer, now_ms));
        now_ms += 300000;
        TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, now_ms));
        TEST_ASSERT_EQUAL_INT(i + 1, timer.alarm.used_count);
    }
    int64_t deadline_ms = timer.deadline_ms;
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&timer, now_ms + 1));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, timer.alarm.state);
    TEST_ASSERT_EQUAL_INT(3, timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT64(deadline_ms, timer.deadline_ms);
}

/* 10分に達した後の操作で停止期限を延ばせないことを確認する。 */
static void test_expired_snooze_is_refused(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&timer, 601000));
    TEST_ASSERT_EQUAL_INT(0, timer.alarm.used_count);
    TEST_ASSERT_EQUAL_INT64(601000, timer.deadline_ms);
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, 601000));
    nk_alarm_timer early = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&early, 3, 5, 1000));
    TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&early, 600999));
    TEST_ASSERT_EQUAL_INT64(900999, early.deadline_ms);
}

/* 確認が遅れても再鳴動の期限はずらさず、10分過ぎた待機は直接停止する。 */
static void test_late_update_does_not_extend_deadline(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&timer, 2000));
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, 901999));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(902000, timer.deadline_ms);
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, 902000));
    nk_alarm_timer missed = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&missed, 3, 5, 1000));
    TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&missed, 2000));
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&missed, 902000));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, missed.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, missed.alarm.used_count);
    TEST_ASSERT_EQUAL_INT64(0, missed.deadline_ms);
}

/* 不正な設定と、負の時刻・前回より古い時刻を拒否する。 */
static void test_invalid_arguments_and_backwards_clock(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_FALSE(nk_alarm_timer_start(NULL, 3, 5, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(NULL, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_update(NULL, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_stop(NULL));
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 3, 0, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 3, 6, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 3, 20, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, -1, 5, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 6, 5, 0));
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 3, 5, -1));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, timer.alarm.state);
    TEST_ASSERT_EQUAL_INT64(0, timer.deadline_ms);
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, -1));
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, 999));
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&timer, 999));
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, 1001));
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&timer, 1000));
    TEST_ASSERT_EQUAL_INT64(1001, timer.last_ms);
    TEST_ASSERT_EQUAL_INT64(601000, timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT(0, timer.alarm.used_count);
}

/* 大きな時刻の加算でもオーバーフローせず、計算できない予約は回数を消費しない。 */
static void test_timestamp_overflow_boundaries(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_FALSE(nk_alarm_timer_start(&timer, 3, 5, INT64_MAX - 599999));
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, INT64_MAX - 600000));
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, timer.deadline_ms);
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, INT64_MAX - 1));
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&timer, INT64_MAX));
    nk_alarm_timer near_end = {0};
    int64_t now_ms = INT64_MAX - 601000;
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&near_end, 3, 5, now_ms));
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&near_end, now_ms + 1));
    TEST_ASSERT_EQUAL_INT(0, near_end.alarm.used_count);
    TEST_ASSERT_EQUAL_INT64(INT64_MAX - 1000, near_end.deadline_ms);
    nk_alarm_timer exact = {0};
    now_ms = INT64_MAX - 1500000;
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&exact, 3, 15, now_ms));
    TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&exact, now_ms));
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&exact, INT64_MAX - 600000));
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, exact.deadline_ms);
    TEST_ASSERT_TRUE(nk_alarm_timer_update(&exact, INT64_MAX));
}

/* 手動停止で待機期限を捨て、次の開始で回数を初期化できることを確認する。 */
static void test_manual_stop_and_restart(void) {
    nk_alarm_timer timer = {0};
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&timer, 2000));
    TEST_ASSERT_TRUE(nk_alarm_timer_stop(&timer));
    TEST_ASSERT_EQUAL_INT64(0, timer.deadline_ms);
    TEST_ASSERT_EQUAL_INT(1, timer.alarm.used_count);
    TEST_ASSERT_FALSE(nk_alarm_timer_update(&timer, 902000));
    TEST_ASSERT_TRUE(nk_alarm_timer_stop(&timer));
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 0, 15, 902001));
    TEST_ASSERT_EQUAL_INT(0, timer.alarm.used_count);
    TEST_ASSERT_FALSE(nk_alarm_timer_snooze(&timer, 902001));
    TEST_ASSERT_TRUE(nk_alarm_timer_stop(&timer));
}

/* 時間の判断に関するテストを実行する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_start_sets_timeout);
    RUN_TEST(test_ten_minute_boundary);
    RUN_TEST(test_all_snooze_intervals);
    RUN_TEST(test_repeated_snooze_limit);
    RUN_TEST(test_expired_snooze_is_refused);
    RUN_TEST(test_late_update_does_not_extend_deadline);
    RUN_TEST(test_invalid_arguments_and_backwards_clock);
    RUN_TEST(test_timestamp_overflow_boundaries);
    RUN_TEST(test_manual_stop_and_restart);
    return UNITY_END();
}
