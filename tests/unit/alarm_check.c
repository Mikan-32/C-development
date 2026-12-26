#include "alarm.h"
#include "unity.h"

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

/* 上限3回では3回目まで使え、使用済み回数が3以上なら許可しない。 */
static void test_default_limit(void) {
    TEST_ASSERT_TRUE(nk_alarm_can_snooze(0, 3));
    TEST_ASSERT_TRUE(nk_alarm_can_snooze(2, 3));
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(3, 3));
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(4, 3));
}

/* 設定上限の0回・1回・5回で、上限に達する前後を確認する。 */
static void test_limit_boundaries(void) {
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(0, 0));
    TEST_ASSERT_TRUE(nk_alarm_can_snooze(0, 1));
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(1, 1));
    TEST_ASSERT_TRUE(nk_alarm_can_snooze(0, 5));
    TEST_ASSERT_TRUE(nk_alarm_can_snooze(4, 5));
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(5, 5));
}

/* 不正な使用回数や、設定できない上限で許可が出ないことを確認する。 */
static void test_invalid_counts(void) {
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(-1, 3));
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(0, -1));
    TEST_ASSERT_FALSE(nk_alarm_can_snooze(0, 6));
}

/* スヌーズ可否の3つのテストを実行する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_default_limit);
    RUN_TEST(test_limit_boundaries);
    RUN_TEST(test_invalid_counts);
    return UNITY_END();
}
