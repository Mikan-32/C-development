#include "android_alarm_events.h"
#include "unity.h"

void setUp(void);

void tearDown(void);

// 通知を前のテストから持ち越さないようにする。
void setUp(void) {
    nk_alarm_events_reset_for_test();
}

// 通知を次のテストへ持ち越さないようにする。
void tearDown(void) {
    nk_alarm_events_reset_for_test();
}

// 取り出した通知の種類・予約ID・時刻を確認する。
static void check_event(nk_alarm_event_kind kind, int id, int64_t elapsed_ms) {
    nk_alarm_event event = {0};

    TEST_ASSERT_TRUE(nk_alarm_events_take(&event));
    TEST_ASSERT_EQUAL_INT(kind, event.kind);
    TEST_ASSERT_EQUAL_INT(id, event.alarm_id);
    TEST_ASSERT_EQUAL_INT64(elapsed_ms, event.elapsed_ms);
}

// 手動と自動モードの予約IDを、変更せずに受け渡すことを確認する。
static void test_alarm_schedule_preserves_ids(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, 100));
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(201, 0, 200));

    check_event(NK_ALARM_EVENT_RING, 80001, 100);
    check_event(NK_ALARM_EVENT_RING, 201, 200);
}

// カーテンや就寝通知を、アラーム到来として扱わないことを確認する。
static void test_other_schedule_kinds_are_ignored(void) {
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_scheduled(80001, 1, 100));
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_scheduled(80001, 2, 100));
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_scheduled(80001, 3, 100));
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_scheduled(80001, -1, 100));

    nk_alarm_event event = {0};
    TEST_ASSERT_FALSE(nk_alarm_events_take(&event));
}

// Androidの操作番号0をスヌーズ、1を停止へ変換することを確認する。
static void test_stop_and_snooze_are_distinct(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_action(0, 80001, 300));
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_action(1, 201, 400));

    check_event(NK_ALARM_EVENT_SNOOZE, 80001, 300);
    check_event(NK_ALARM_EVENT_STOP, 201, 400);
}

// 計測停止や自動モードの操作を、アラーム操作として扱わないことを確認する。
static void test_other_actions_are_ignored(void) {
    for (int action = 2; action <= 4; action++) {
        TEST_ASSERT_FALSE(nk_android_alarm_events_on_action(action, 80001, 100));
    }

    TEST_ASSERT_FALSE(nk_android_alarm_events_on_action(-1, 80001, 100));

    nk_alarm_event event = {0};
    TEST_ASSERT_FALSE(nk_alarm_events_take(&event));
}

// 不正な予約IDや経過時間を、受信箱へ登録しないことを確認する。
static void test_invalid_values_are_rejected(void) {
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_scheduled(0, 0, 100));
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_scheduled(100000, 0, 100));
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_action(1, -1, 100));
    TEST_ASSERT_FALSE(nk_android_alarm_events_on_action(0, 80001, -1));

    nk_alarm_event event = {0};
    TEST_ASSERT_FALSE(nk_alarm_events_take(&event));
}

// JNIやAndroid端末を使わず、通知番号の変換をテストする。
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_alarm_schedule_preserves_ids);
    RUN_TEST(test_other_schedule_kinds_are_ignored);
    RUN_TEST(test_stop_and_snooze_are_distinct);
    RUN_TEST(test_other_actions_are_ignored);
    RUN_TEST(test_invalid_values_are_rejected);
    return UNITY_END();
}
