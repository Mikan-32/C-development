#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "alarm_calendar.h"
#include "unity.h"

#include <stdlib.h>
#include <time.h>

void setUp(void);
void tearDown(void);

// このテストプロセスだけのタイムゾーンを切り替える。
static void use_test_timezone(const char *timezone) {
#if defined(_WIN32)
    TEST_ASSERT_EQUAL_INT(0, _putenv_s("TZ", timezone));
    _tzset();
#else
    TEST_ASSERT_EQUAL_INT(0, setenv("TZ", timezone, 1));
    tzset();
#endif
}

// PCのタイムゾーンに左右されないよう、各テストをUTCで始める。
void setUp(void) {
    use_test_timezone("UTC0");
}

void tearDown(void) {
}

// 平日6時30分、休日9時の設定を作る。
static nk_alarm_settings test_settings(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();

    settings.weekend = (nk_alarm_day_setting){.enabled = true, .hour = 9, .minute = 0};

    return settings;
}

// 同じ日付から、平日用と休日用の候補を別々に作ることを確認する。
static void test_builds_current_day_candidates(void) {
    nk_alarm_settings settings = test_settings();
    nk_alarm_calendar calendar;
    int64_t now_ms = INT64_C(1704067200017);

    TEST_ASSERT_TRUE(nk_alarm_calendar_make(&settings, now_ms, &calendar));

    TEST_ASSERT_EQUAL_INT64(now_ms, calendar.utc_now_ms);
    TEST_ASSERT_EQUAL_INT(1, calendar.weekday);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1704090600000), calendar.weekday_ms[0]);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1704099600000), calendar.weekend_ms[0]);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1704609000000), calendar.weekday_ms[6]);
}

// 12月31日から翌年1月1日への繰り上がりを確認する。
static void test_crosses_year_boundary(void) {
    nk_alarm_settings settings = test_settings();
    nk_alarm_calendar calendar;

    TEST_ASSERT_TRUE(nk_alarm_calendar_make(&settings, INT64_C(1735686000000), &calendar));

    TEST_ASSERT_EQUAL_INT(2, calendar.weekday);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1735713000000), calendar.weekday_ms[1]);
}

// うるう年の2月29日を経て、3月1日へ進むことを確認する。
static void test_crosses_leap_day(void) {
    nk_alarm_settings settings = test_settings();
    nk_alarm_calendar calendar;

    TEST_ASSERT_TRUE(nk_alarm_calendar_make(&settings, INT64_C(1709078400000), &calendar));

    TEST_ASSERT_EQUAL_INT(3, calendar.weekday);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1709188200000), calendar.weekday_ms[1]);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1709283600000), calendar.weekend_ms[2]);
}

// 日本時間の候補がUTCでは前日になる場合も、正しく変換することを確認する。
static void test_uses_timezone_offset(void) {
    use_test_timezone("JST-9");

    nk_alarm_settings settings = test_settings();
    nk_alarm_calendar calendar;

    TEST_ASSERT_TRUE(nk_alarm_calendar_make(&settings, INT64_C(1704067200000), &calendar));

    TEST_ASSERT_EQUAL_INT(1, calendar.weekday);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1704058200000), calendar.weekday_ms[0]);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1704144600000), calendar.weekday_ms[1]);
}

// 不正な入力では、呼び出し側の結果を書き換えないことを確認する。
static void test_invalid_arguments_preserve_output(void) {
    nk_alarm_settings settings = test_settings();
    nk_alarm_calendar calendar = {.utc_now_ms = 123, .weekday = 42};
    calendar.weekday_ms[0] = 456;

    TEST_ASSERT_FALSE(nk_alarm_calendar_make(NULL, 0, &calendar));
    TEST_ASSERT_FALSE(nk_alarm_calendar_make(&settings, -1, &calendar));
    TEST_ASSERT_FALSE(nk_alarm_calendar_make(&settings, 0, NULL));

    settings.weekday.hour = 24;

    TEST_ASSERT_FALSE(nk_alarm_calendar_make(&settings, 0, &calendar));

    TEST_ASSERT_EQUAL_INT64(123, calendar.utc_now_ms);
    TEST_ASSERT_EQUAL_INT(42, calendar.weekday);
    TEST_ASSERT_EQUAL_INT64(456, calendar.weekday_ms[0]);
}

// 日時変換やミリ秒換算の範囲を超えた場合に、結果を保持することを確認する。
static void test_out_of_range_preserves_output(void) {
    nk_alarm_settings settings = test_settings();
    nk_alarm_calendar calendar = {.utc_now_ms = 123, .weekday = 42};

    TEST_ASSERT_FALSE(nk_alarm_calendar_make(&settings, INT64_MAX, &calendar));

    TEST_ASSERT_EQUAL_INT64(123, calendar.utc_now_ms);
    TEST_ASSERT_EQUAL_INT(42, calendar.weekday);
}

// 日付・時差・失敗時の結果保持を確認する。
int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_builds_current_day_candidates);
    RUN_TEST(test_crosses_year_boundary);
    RUN_TEST(test_crosses_leap_day);
    RUN_TEST(test_uses_timezone_offset);
    RUN_TEST(test_invalid_arguments_preserve_output);
    RUN_TEST(test_out_of_range_preserves_output);

    return UNITY_END();
}
