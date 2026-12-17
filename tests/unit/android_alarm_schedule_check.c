#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "alarm_calendar.h"
#include "android_alarm_schedule.h"
#include "android_bridge.h"
#include "unity.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HOUR_MS INT64_C(3600000)
#define DAY_MS  (24 * HOUR_MS)
#define BASE_MS INT64_C(1704067200000)

static nk_android_alarm_clock s_clock;
static nk_result s_clock_result;
static nk_result s_schedule_result;
static nk_result s_cancel_result;
static int s_clock_calls;
static int s_schedule_calls;
static int s_cancel_calls;
static int64_t s_scheduled_ms;
static bool s_snooze_allowed;

void setUp(void);
void tearDown(void);

/* Android呼び出しの代わりに、月曜6時の時計と成功する予約処理を用意する。 */
void setUp(void) {
#if defined(_WIN32)
    TEST_ASSERT_EQUAL_INT(0, _putenv_s("TZ", "UTC0"));
    _tzset();
#else
    TEST_ASSERT_EQUAL_INT(0, setenv("TZ", "UTC0", 1));
    tzset();
#endif
    s_clock = (nk_android_alarm_clock){.utc_now_ms = BASE_MS + 6 * HOUR_MS, .weekday = 1};
    for (int day = 0; day < 7; ++day) {
        s_clock.weekday_ms[day] = BASE_MS + day * DAY_MS + 390 * INT64_C(60000);
        s_clock.weekend_ms[day] = BASE_MS + day * DAY_MS + 9 * HOUR_MS;
    }
    s_clock_result = NK_OK;
    s_schedule_result = NK_OK;
    s_cancel_result = NK_OK;
    s_clock_calls = 0;
    s_schedule_calls = 0;
    s_cancel_calls = 0;
    s_scheduled_ms = 0;
    s_snooze_allowed = false;
}

void tearDown(void) {
}

/* JNIで時計を読む代わりに、用意した同一日時の候補を返す。 */
nk_result nk_android_bridge_alarm_clock(const nk_alarm_settings *settings,
                                        nk_android_alarm_clock *out_clock) {
    TEST_ASSERT_TRUE(nk_alarm_settings_valid(settings));
    ++s_clock_calls;
    if (s_clock_result == NK_OK) {
        *out_clock = s_clock;
    }
    return s_clock_result;
}

/* Androidへの予約内容を記録し、指定した結果を返す。 */
nk_result nk_android_bridge_alarm_schedule(int id, int64_t at_utc_ms, bool snooze_allowed,
                                           const char *title, const char *body) {
    ++s_schedule_calls;
    TEST_ASSERT_EQUAL_INT(NK_ANDROID_USER_ALARM_ID, id);
    s_snooze_allowed = snooze_allowed;
    TEST_ASSERT_EQUAL_STRING("ねむのき", title);
    TEST_ASSERT_EQUAL_STRING("起きる時刻です", body);
    s_scheduled_ms = at_utc_ms;
    return s_schedule_result;
}

/* 取り消しが同じ予約IDへ送られることを確認し、指定した結果を返す。 */
nk_result nk_android_bridge_alarm_cancel(int id) {
    ++s_cancel_calls;
    TEST_ASSERT_EQUAL_INT(NK_ANDROID_USER_ALARM_ID, id);
    return s_cancel_result;
}

/* 失敗で結果が書き換わらないか調べる目印を作る。 */
static nk_alarm_next marker(void) {
    return (nk_alarm_next){.enabled = true, .days_ahead = 42, .at_utc_ms = 123};
}

/* 次回選択の結果をそのままAndroidへ予約する。 */
static void test_selects_and_registers_next_alarm(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_alarm_next next = {0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_TRUE(next.enabled);
    TEST_ASSERT_EQUAL_INT(0, next.days_ahead);
    TEST_ASSERT_EQUAL_INT64(s_clock.weekday_ms[0], s_scheduled_ms);
    TEST_ASSERT_EQUAL_INT64(s_scheduled_ms, next.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(1, s_clock_calls);
    TEST_ASSERT_EQUAL_INT(1, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(0, s_cancel_calls);
    TEST_ASSERT_TRUE(s_snooze_allowed);
}

/* 金曜の時刻を過ぎ、休日オフなら月曜の候補を予約する。 */
static void test_skips_disabled_weekend(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    s_clock.weekday = 5;
    s_clock.utc_now_ms += 2 * HOUR_MS;
    nk_alarm_next next = {0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(3, next.days_ahead);
    TEST_ASSERT_EQUAL_INT64(s_clock.weekday_ms[3], s_scheduled_ms);
}

/* 土曜は別に変換した休日9時の候補を使う。 */
static void test_uses_weekend_conversion(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekend = (nk_alarm_day_setting){.enabled = true, .hour = 9, .minute = 0};
    s_clock.weekday = 6;
    nk_alarm_next next = {0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(9, next.hour);
    TEST_ASSERT_EQUAL_INT64(s_clock.weekend_ms[0], s_scheduled_ms);
}

/* 両方オフなら時計や予約を呼ばず、既存の予約だけを取り消す。 */
static void test_disabled_cancels_without_reading_clock(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekday.enabled = false;
    s_clock_result = NK_ERROR_IO;
    nk_alarm_next next = marker();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_FALSE(next.enabled);
    TEST_ASSERT_EQUAL_INT(0, s_clock_calls);
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(1, s_cancel_calls);
}

/* 変換失敗・許可不足・予約失敗を伝え、成功した結果を返さない。 */
static void test_failures_preserve_output(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_alarm_next next = marker();
    s_clock_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    s_clock_result = NK_ERROR_NOT_RUNNING;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    s_clock_result = NK_OK;
    s_schedule_result = NK_ERROR_PERMISSION_REQUIRED;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_PERMISSION_REQUIRED, nk_android_alarm_apply(&settings, &next));
    s_schedule_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(42, next.days_ahead);
    TEST_ASSERT_EQUAL_INT64(123, next.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(0, s_cancel_calls);
}

/* 取り消しに失敗した場合は、オフにできた結果を返さない。 */
static void test_cancel_failure_preserves_output(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekday.enabled = false;
    s_cancel_result = NK_ERROR_IO;
    nk_alarm_next next = marker();
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_TRUE(next.enabled);
    TEST_ASSERT_EQUAL_INT(42, next.days_ahead);
}

/* 不正な曜日や変換結果で予約・取り消しを行わない。 */
static void test_bad_clock_does_not_schedule(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_alarm_next next = marker();
    s_clock.weekday = 7;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_apply(&settings, &next));
    s_clock.weekday = 1;
    s_clock.weekday_ms[0] = -1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(0, s_cancel_calls);
    TEST_ASSERT_EQUAL_INT(42, next.days_ahead);
}

/* 不正な設定とNULLは、OS側の処理を呼ぶ前に拒否する。 */
static void test_invalid_arguments(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_alarm_next next = marker();
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_apply(NULL, &next));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_apply(&settings, NULL));
    settings.weekday.hour = 24;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(0, s_clock_calls);
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(0, s_cancel_calls);
}

// 設定回数が0ならスヌーズを出さず、1以上なら通知で操作できることを確認する。
static void test_snooze_flag_follows_limit(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_alarm_next next = {0};

    settings.max_count = 0;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_FALSE(s_snooze_allowed);

    settings.max_count = 1;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_TRUE(s_snooze_allowed);
    TEST_ASSERT_EQUAL_INT(2, s_schedule_calls);
}

// Cの日付変換から次回選択・予約までを接続し、年越しを確認する。
static void test_real_calendar_selects_next_year(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_alarm_calendar calendar;

    TEST_ASSERT_TRUE(nk_alarm_calendar_make(&settings, INT64_C(1735686000000), &calendar));

    s_clock.utc_now_ms = calendar.utc_now_ms;
    s_clock.weekday = calendar.weekday;

    for (int day = 0; day < 7; ++day) {
        s_clock.weekday_ms[day] = calendar.weekday_ms[day];
        s_clock.weekend_ms[day] = calendar.weekend_ms[day];
    }

    nk_alarm_next next = {0};

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_apply(&settings, &next));
    TEST_ASSERT_EQUAL_INT(1, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(3, next.weekday);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1735713000000), s_scheduled_ms);
    TEST_ASSERT_EQUAL_INT64(s_scheduled_ms, next.at_utc_ms);
}

/* 日時選択からOS予約までの接続を、失敗時も含めて確認する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_selects_and_registers_next_alarm);
    RUN_TEST(test_skips_disabled_weekend);
    RUN_TEST(test_uses_weekend_conversion);
    RUN_TEST(test_disabled_cancels_without_reading_clock);
    RUN_TEST(test_failures_preserve_output);
    RUN_TEST(test_cancel_failure_preserves_output);
    RUN_TEST(test_bad_clock_does_not_schedule);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_snooze_flag_follows_limit);
    RUN_TEST(test_real_calendar_selects_next_year);
    return UNITY_END();
}
