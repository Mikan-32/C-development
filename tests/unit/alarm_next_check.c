#include "alarm_next.h"
#include "unity.h"

#include <stddef.h>

#define MINUTE_MS INT64_C(60000)
#define HOUR_MS   (60 * MINUTE_MS)
#define DAY_MS    (24 * HOUR_MS)
#define BASE_MS   INT64_C(1704067200000)

typedef struct test_calendar {
    int64_t midnight_ms[7];
    int fail_day;
    bool negative_time;
    bool leave_output;
    int calls;
} test_calendar;

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

/* OSから渡される日時変換の代わりに、日ごとのUTCの開始時刻を用意する。 */
static test_calendar make_calendar(void) {
    test_calendar calendar = {.fail_day = -1};
    for (int i = 0; i < 7; ++i) {
        calendar.midnight_ms[i] = BASE_MS + i * DAY_MS;
    }
    return calendar;
}

/* 指定日の時・分をUTCへ変換する。異常系のテスト用に失敗も返せる。 */
static bool resolve_time(void *context, int days, int hour, int minute, int64_t *out_utc_ms) {
    test_calendar *calendar = context;
    if (calendar == NULL || days < 0 || days >= 7 || hour < 0 || hour > 23 || minute < 0 ||
        minute > 59 || out_utc_ms == NULL) {
        return false;
    }
    ++calendar->calls;
    if (days == calendar->fail_day) {
        return false;
    }
    if (calendar->leave_output) {
        return true;
    }
    *out_utc_ms = calendar->negative_time
                      ? -1
                      : calendar->midnight_ms[days] + hour * HOUR_MS + minute * MINUTE_MS;
    return true;
}

/* 失敗時に変更されていないことを確かめるため、目印となる値を作る。 */
static nk_alarm_next sentinel(void) {
    return (nk_alarm_next){.enabled = true,
                           .days_ahead = 42,
                           .weekday = 42,
                           .hour = 42,
                           .minute = 42,
                           .at_utc_ms = INT64_C(424242)};
}

/* 構造体の各値を比較し、失敗時に出力が部分更新されていないことを確認する。 */
static void assert_unchanged(const nk_alarm_next *value) {
    TEST_ASSERT_TRUE(value->enabled);
    TEST_ASSERT_EQUAL_INT(42, value->days_ahead);
    TEST_ASSERT_EQUAL_INT(42, value->weekday);
    TEST_ASSERT_EQUAL_INT(42, value->hour);
    TEST_ASSERT_EQUAL_INT(42, value->minute);
    TEST_ASSERT_EQUAL_INT64(INT64_C(424242), value->at_utc_ms);
}

/* 月曜日の設定時刻より前なら、今日の6:30を選ぶ。 */
static void test_today_before_alarm(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    test_calendar calendar = make_calendar();
    nk_alarm_next next = {0};
    TEST_ASSERT_TRUE(
        nk_alarm_next_find(&settings, 1, BASE_MS + 6 * HOUR_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_TRUE(next.enabled);
    TEST_ASSERT_EQUAL_INT(0, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(1, next.weekday);
    TEST_ASSERT_EQUAL_INT(6, next.hour);
    TEST_ASSERT_EQUAL_INT(30, next.minute);
    TEST_ASSERT_EQUAL_INT64(BASE_MS + 390 * MINUTE_MS, next.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(1, calendar.calls);
}

/* 設定時刻の1ミリ秒前・同時・1ミリ秒後で、今日と翌日の選択を確認する。 */
static void test_exact_time_boundary(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    int64_t at_ms = BASE_MS + 390 * MINUTE_MS;
    for (int offset = -1; offset <= 1; ++offset) {
        test_calendar calendar = make_calendar();
        nk_alarm_next next = {0};
        TEST_ASSERT_TRUE(
            nk_alarm_next_find(&settings, 2, at_ms + offset, resolve_time, &calendar, &next));
        int expected_days = offset < 0 ? 0 : 1;
        TEST_ASSERT_EQUAL_INT(expected_days, next.days_ahead);
        TEST_ASSERT_EQUAL_INT(2 + expected_days, next.weekday);
        TEST_ASSERT_EQUAL_INT64(at_ms + expected_days * DAY_MS, next.at_utc_ms);
    }
}

/* 金曜日の時刻を過ぎ、休日がオフなら、土日を飛ばして月曜日を選ぶ。 */
static void test_friday_skips_disabled_weekend(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    test_calendar calendar = make_calendar();
    nk_alarm_next next = {0};
    TEST_ASSERT_TRUE(
        nk_alarm_next_find(&settings, 5, BASE_MS + 8 * HOUR_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_EQUAL_INT(3, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(1, next.weekday);
    TEST_ASSERT_EQUAL_INT64(BASE_MS + 3 * DAY_MS + 390 * MINUTE_MS, next.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(2, calendar.calls);
}

/* 土曜日は平日と別の9:15を使い、過ぎた場合は翌日の日曜日を選ぶ。 */
static void test_weekend_uses_its_own_time(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekend = (nk_alarm_day_setting){.enabled = true, .hour = 9, .minute = 15};
    for (int passed = 0; passed < 2; ++passed) {
        test_calendar calendar = make_calendar();
        nk_alarm_next next = {0};
        int hour = passed ? 10 : 8;
        TEST_ASSERT_TRUE(nk_alarm_next_find(&settings, 6, BASE_MS + hour * HOUR_MS, resolve_time,
                                            &calendar, &next));
        TEST_ASSERT_EQUAL_INT(passed, next.days_ahead);
        TEST_ASSERT_EQUAL_INT(passed ? 0 : 6, next.weekday);
        TEST_ASSERT_EQUAL_INT(9, next.hour);
        TEST_ASSERT_EQUAL_INT(15, next.minute);
        TEST_ASSERT_EQUAL_INT64(BASE_MS + passed * DAY_MS + 555 * MINUTE_MS, next.at_utc_ms);
    }
}

/* 日曜の休日設定を過ぎたら、翌月曜は平日の時刻へ切り替わる。 */
static void test_sunday_switches_to_weekday(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekend = (nk_alarm_day_setting){.enabled = true, .hour = 9, .minute = 0};
    test_calendar calendar = make_calendar();
    nk_alarm_next next = {0};
    TEST_ASSERT_TRUE(
        nk_alarm_next_find(&settings, 0, BASE_MS + 10 * HOUR_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_EQUAL_INT(1, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(1, next.weekday);
    TEST_ASSERT_EQUAL_INT(6, next.hour);
    TEST_ASSERT_EQUAL_INT(30, next.minute);
}

/* 平日オフで日曜の時刻を過ぎた場合、6日先の土曜日まで探せる。 */
static void test_weekend_only_searches_six_days_ahead(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekday.enabled = false;
    settings.weekend = (nk_alarm_day_setting){.enabled = true, .hour = 9, .minute = 0};
    test_calendar calendar = make_calendar();
    nk_alarm_next next = {0};
    TEST_ASSERT_TRUE(
        nk_alarm_next_find(&settings, 0, BASE_MS + 10 * HOUR_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_EQUAL_INT(6, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(6, next.weekday);
    TEST_ASSERT_EQUAL_INT64(BASE_MS + 6 * DAY_MS + 9 * HOUR_MS, next.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(2, calendar.calls);
}

/* 両方オフなら日時変換を呼ばず、予約なしの結果を返す。 */
static void test_both_disabled_returns_no_alarm(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekday.enabled = false;
    test_calendar calendar = make_calendar();
    calendar.fail_day = 0;
    nk_alarm_next next = sentinel();
    TEST_ASSERT_TRUE(nk_alarm_next_find(&settings, 1, BASE_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_FALSE(next.enabled);
    TEST_ASSERT_EQUAL_INT(0, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(0, next.weekday);
    TEST_ASSERT_EQUAL_INT(0, next.hour);
    TEST_ASSERT_EQUAL_INT(0, next.minute);
    TEST_ASSERT_EQUAL_INT64(0, next.at_utc_ms);
    TEST_ASSERT_EQUAL_INT(0, calendar.calls);
}

/* 23時間・25時間の日を含んでも、変換されたUTCを24時間固定で上書きしない。 */
static void test_uses_resolved_time_on_short_and_long_days(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    for (int shift = -1; shift <= 1; shift += 2) {
        test_calendar calendar = make_calendar();
        for (int day = 1; day < 7; ++day) {
            calendar.midnight_ms[day] += shift * HOUR_MS;
        }
        nk_alarm_next next = {0};
        TEST_ASSERT_TRUE(nk_alarm_next_find(&settings, 1, BASE_MS + 8 * HOUR_MS, resolve_time,
                                            &calendar, &next));
        TEST_ASSERT_EQUAL_INT(1, next.days_ahead);
        TEST_ASSERT_EQUAL_INT64(BASE_MS + DAY_MS + shift * HOUR_MS + 390 * MINUTE_MS,
                                next.at_utc_ms);
    }
}

/* UTCと現地の日付の境界がずれていても、渡された曜日と変換結果を使う。 */
static void test_local_weekday_is_not_derived_from_utc(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    test_calendar calendar = make_calendar();
    for (int day = 0; day < 7; ++day) {
        calendar.midnight_ms[day] -= 9 * HOUR_MS;
    }
    nk_alarm_next next = {0};
    TEST_ASSERT_TRUE(
        nk_alarm_next_find(&settings, 1, BASE_MS - 4 * HOUR_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_EQUAL_INT(0, next.days_ahead);
    TEST_ASSERT_EQUAL_INT(1, next.weekday);
    TEST_ASSERT_EQUAL_INT64(BASE_MS - 9 * HOUR_MS + 390 * MINUTE_MS, next.at_utc_ms);
}

/* NULL・曜日・現在時刻・設定値の異常を拒否し、出力を変更しない。 */
static void test_invalid_arguments_keep_output(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    test_calendar calendar = make_calendar();
    nk_alarm_next next = sentinel();
    TEST_ASSERT_FALSE(nk_alarm_next_find(NULL, 1, BASE_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, -1, BASE_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, 7, BASE_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, 1, -1, resolve_time, &calendar, &next));
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, 1, BASE_MS, NULL, &calendar, &next));
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, 1, BASE_MS, resolve_time, &calendar, NULL));
    settings.weekend.minute = 60;
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, 1, BASE_MS, resolve_time, &calendar, &next));
    assert_unchanged(&next);
    TEST_ASSERT_EQUAL_INT(0, calendar.calls);
}

/* 今日を見送ったあとに変換が失敗しても、出力を途中まで書き換えない。 */
static void test_resolver_failure_keeps_output(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    test_calendar calendar = make_calendar();
    calendar.fail_day = 1;
    nk_alarm_next next = sentinel();
    TEST_ASSERT_FALSE(
        nk_alarm_next_find(&settings, 1, BASE_MS + 8 * HOUR_MS, resolve_time, &calendar, &next));
    assert_unchanged(&next);
    TEST_ASSERT_EQUAL_INT(2, calendar.calls);
}

/* 変換処理が負の時刻を返す、または出力を書かない場合も成功にしない。 */
static void test_invalid_resolver_output_is_rejected(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    for (int leave = 0; leave < 2; ++leave) {
        test_calendar calendar = make_calendar();
        calendar.negative_time = leave == 0;
        calendar.leave_output = leave != 0;
        nk_alarm_next next = sentinel();
        TEST_ASSERT_FALSE(
            nk_alarm_next_find(&settings, 1, BASE_MS, resolve_time, &calendar, &next));
        assert_unchanged(&next);
    }
}

/* 全候補が過去になる異常な変換でも、探索を終えて失敗を返す。 */
static void test_search_is_bounded_when_all_times_are_past(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekend.enabled = true;
    test_calendar calendar = make_calendar();
    for (int day = 0; day < 7; ++day) {
        calendar.midnight_ms[day] = 0;
    }
    nk_alarm_next next = sentinel();
    TEST_ASSERT_FALSE(nk_alarm_next_find(&settings, 1, BASE_MS, resolve_time, &calendar, &next));
    TEST_ASSERT_EQUAL_INT(7, calendar.calls);
    assert_unchanged(&next);
}

/* 次回アラームの選択と、日時変換の境界・失敗時の動作をまとめて確認する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_today_before_alarm);
    RUN_TEST(test_exact_time_boundary);
    RUN_TEST(test_friday_skips_disabled_weekend);
    RUN_TEST(test_weekend_uses_its_own_time);
    RUN_TEST(test_sunday_switches_to_weekday);
    RUN_TEST(test_weekend_only_searches_six_days_ahead);
    RUN_TEST(test_both_disabled_returns_no_alarm);
    RUN_TEST(test_uses_resolved_time_on_short_and_long_days);
    RUN_TEST(test_local_weekday_is_not_derived_from_utc);
    RUN_TEST(test_invalid_arguments_keep_output);
    RUN_TEST(test_resolver_failure_keeps_output);
    RUN_TEST(test_invalid_resolver_output_is_rejected);
    RUN_TEST(test_search_is_bounded_when_all_times_are_past);
    return UNITY_END();
}
