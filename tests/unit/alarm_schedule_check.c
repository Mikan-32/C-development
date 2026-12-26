#include "alarm_schedule.h"
#include "alarm_timer.h"
#include "unity.h"

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

/* スヌーズで決まった経過時間の期限を、UTCの予約時刻に変換する。 */
static void test_snooze_deadline_to_utc(void) {
    nk_alarm_timer timer = {0};
    int64_t utc_ms = INT64_C(1800000000000);
    int64_t at_ms = 0;
    TEST_ASSERT_TRUE(nk_alarm_timer_start(&timer, 3, 5, 1000));
    TEST_ASSERT_TRUE(nk_alarm_timer_snooze(&timer, 2000));
    TEST_ASSERT_TRUE(nk_alarm_schedule_time(utc_ms, 2000, timer.deadline_ms, &at_ms));
    TEST_ASSERT_EQUAL_INT64(utc_ms + 300000, at_ms);
    TEST_ASSERT_TRUE(nk_alarm_schedule_time(utc_ms + 400, 2400, timer.deadline_ms, &at_ms));
    TEST_ASSERT_EQUAL_INT64(utc_ms + 300000, at_ms);
}

/* 経過時間が0の場合と、期限の1ミリ秒前も正しく変換する。 */
static void test_zero_and_last_millisecond(void) {
    int64_t at_ms = -1;
    TEST_ASSERT_TRUE(nk_alarm_schedule_time(0, 0, 1, &at_ms));
    TEST_ASSERT_EQUAL_INT64(1, at_ms);
    TEST_ASSERT_TRUE(nk_alarm_schedule_time(5000, 9999, 10000, &at_ms));
    TEST_ASSERT_EQUAL_INT64(5001, at_ms);
}

/* 期限切れ・負の時刻・出力先なしを拒否し、出力を変更しない。 */
static void test_invalid_inputs_keep_output(void) {
    int64_t at_ms = 123;
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(100, 200, 200, &at_ms));
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(100, 200, 199, &at_ms));
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(-1, 0, 1, &at_ms));
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(0, -1, 1, &at_ms));
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(0, 0, -1, &at_ms));
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(0, 0, 1, NULL));
    TEST_ASSERT_EQUAL_INT64(123, at_ms);
}

/* 最大値ちょうどは受け付け、最大値を超える加算は拒否する。 */
static void test_overflow_boundary(void) {
    int64_t at_ms = 0;
    TEST_ASSERT_TRUE(nk_alarm_schedule_time(INT64_MAX - 5, 10, 15, &at_ms));
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, at_ms);
    at_ms = 123;
    TEST_ASSERT_FALSE(nk_alarm_schedule_time(INT64_MAX - 4, 10, 15, &at_ms));
    TEST_ASSERT_EQUAL_INT64(123, at_ms);
    TEST_ASSERT_TRUE(nk_alarm_schedule_time(0, 0, INT64_MAX, &at_ms));
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, at_ms);
}

/* 時計の変換について、通常値・境界値・失敗時の動作を確認する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_snooze_deadline_to_utc);
    RUN_TEST(test_zero_and_last_millisecond);
    RUN_TEST(test_invalid_inputs_keep_output);
    RUN_TEST(test_overflow_boundary);
    return UNITY_END();
}
