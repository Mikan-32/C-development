#include "alarm.h"
#include "unity.h"

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

/* 停止から開始でき、動作中の再開始で使用回数や上限を変えられないことを確認する。 */
static void test_start_and_reject_repeated_start(void) {
    nk_alarm alarm = {0};
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, alarm.state);
    TEST_ASSERT_TRUE(nk_alarm_start(&alarm, 3));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, alarm.state);
    TEST_ASSERT_EQUAL_INT(0, alarm.used_count);
    TEST_ASSERT_EQUAL_INT(3, alarm.max_count);
    TEST_ASSERT_FALSE(nk_alarm_start(&alarm, 5));
    TEST_ASSERT_EQUAL_INT(3, alarm.max_count);
    TEST_ASSERT_TRUE(nk_alarm_snooze(&alarm));
    TEST_ASSERT_FALSE(nk_alarm_start(&alarm, 5));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, alarm.state);
    TEST_ASSERT_EQUAL_INT(1, alarm.used_count);
    TEST_ASSERT_EQUAL_INT(3, alarm.max_count);
}

/* 3回スヌーズした後も4回目の鳴動は行い、そこから先のスヌーズだけを拒否する。 */
static void test_three_snoozes_then_final_ring(void) {
    nk_alarm alarm = {0};
    TEST_ASSERT_TRUE(nk_alarm_start(&alarm, 3));
    TEST_ASSERT_FALSE(nk_alarm_resume(&alarm));
    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_TRUE(nk_alarm_snooze(&alarm));
        TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, alarm.state);
        TEST_ASSERT_EQUAL_INT(i + 1, alarm.used_count);
        TEST_ASSERT_FALSE(nk_alarm_snooze(&alarm));
        TEST_ASSERT_EQUAL_INT(i + 1, alarm.used_count);
        TEST_ASSERT_TRUE(nk_alarm_resume(&alarm));
        TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, alarm.state);
    }
    TEST_ASSERT_FALSE(nk_alarm_snooze(&alarm));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, alarm.state);
    TEST_ASSERT_EQUAL_INT(3, alarm.used_count);
}

/* スヌーズ待ちでも停止でき、停止後の再鳴動要求を拒否し、次の開始では回数を戻す。 */
static void test_stop_and_new_alarm(void) {
    nk_alarm alarm = {0};
    TEST_ASSERT_TRUE(nk_alarm_start(&alarm, 3));
    TEST_ASSERT_TRUE(nk_alarm_snooze(&alarm));
    TEST_ASSERT_TRUE(nk_alarm_stop(&alarm));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, alarm.state);
    TEST_ASSERT_EQUAL_INT(1, alarm.used_count);
    TEST_ASSERT_FALSE(nk_alarm_resume(&alarm));
    TEST_ASSERT_FALSE(nk_alarm_snooze(&alarm));
    TEST_ASSERT_TRUE(nk_alarm_stop(&alarm));
    TEST_ASSERT_TRUE(nk_alarm_start(&alarm, 0));
    TEST_ASSERT_EQUAL_INT(0, alarm.used_count);
    TEST_ASSERT_EQUAL_INT(0, alarm.max_count);
    TEST_ASSERT_FALSE(nk_alarm_snooze(&alarm));
    TEST_ASSERT_TRUE(nk_alarm_stop(&alarm));
}

/* NULL・不正な設定・停止中の操作を拒否し、不正な開始で状態が変わらないことを確認する。 */
static void test_invalid_calls(void) {
    nk_alarm alarm = {0};
    TEST_ASSERT_FALSE(nk_alarm_start(NULL, 3));
    TEST_ASSERT_FALSE(nk_alarm_snooze(NULL));
    TEST_ASSERT_FALSE(nk_alarm_resume(NULL));
    TEST_ASSERT_FALSE(nk_alarm_stop(NULL));
    TEST_ASSERT_FALSE(nk_alarm_start(&alarm, -1));
    TEST_ASSERT_FALSE(nk_alarm_start(&alarm, 6));
    TEST_ASSERT_FALSE(nk_alarm_snooze(&alarm));
    TEST_ASSERT_FALSE(nk_alarm_resume(&alarm));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, alarm.state);
    TEST_ASSERT_EQUAL_INT(0, alarm.used_count);
    TEST_ASSERT_EQUAL_INT(0, alarm.max_count);
    TEST_ASSERT_TRUE(nk_alarm_start(&alarm, 5));
}

/* アラームの状態管理に関するテストを実行する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_start_and_reject_repeated_start);
    RUN_TEST(test_three_snoozes_then_final_ring);
    RUN_TEST(test_stop_and_new_alarm);
    RUN_TEST(test_invalid_calls);
    return UNITY_END();
}
