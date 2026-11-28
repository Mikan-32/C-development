#include "data_internal.h"
#include "data_onset_history.h"
#include "unity.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_KEY "onset-history-unit-test-key"

static nk_data *data;
static nk_data_onset_day days[NK_DATA_ONSET_HISTORY_DAYS];

void setUp(void);
void tearDown(void);

static void sql(const char *value) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, value, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static void add_night(int id, const char *date, int onset_min, const char *quality,
                      const char *version) {
    /* この補助関数への文字列はテスト内の固定値だけ。製品APIはバインド変数を使う。 */
    char command[1024];
    int count = snprintf(command, sizeof(command),
                         "INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,"
                         "light_used,night_date,end_reason,app_ver,algo_ver) "
                         "VALUES(%d,CAST(strftime('%%s','%s') AS INTEGER)*1000,"
                         "CAST(strftime('%%s','%s') AS INTEGER)*1000+43200000,0,420,0,0,"
                         "'%s','USER_STOP','test','test');",
                         id, date, date, date);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    sql(command);
    if (version == NULL) {
        return;
    }
    int failed = strcmp(quality, "FAILED") == 0;
    char onset[64];
    count = snprintf(onset, sizeof(onset), "start_ms+%lld", (long long)onset_min * 60000);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(onset));
    count = snprintf(command, sizeof(command),
                     "INSERT INTO night_result(session_id,algo_ver,computed_ms,quality,valid_min,"
                     "tib_min,unknown_min,onset_ms,final_wake_ms) "
                     "SELECT id,'%s',end_ms+1,'%s',420,420,0,%s,%s FROM session WHERE id=%d;",
                     version, quality, failed ? "NULL" : onset, failed ? "NULL" : "end_ms", id);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    sql(command);
}

void setUp(void) {
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    add_night(1, "2026-11-28", 0, "OK", NULL);
    memset(days, 0, sizeof(days));
    days[0].session_id = 777;
}

void tearDown(void) {
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
}

static void load(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_data_onset_history_get(data, 1, "0.1.0", days),
                                  nk_data_last_error(data));
}

static void test_calendar_slots_and_missing_days(void) {
    add_night(2, "2026-11-27", 60, "OK", "0.1.0");
    add_night(3, "2026-11-25", 120, "OK", "0.1.0");
    add_night(4, "2026-11-21", 180, "OK", "0.1.0");
    load();
    TEST_ASSERT_EQUAL_INT64(2, days[0].session_id);
    TEST_ASSERT_EQUAL_INT64(0, days[1].session_id);
    TEST_ASSERT_EQUAL_INT64(3, days[2].session_id);
    TEST_ASSERT_EQUAL_INT64(4, days[6].session_id);
    TEST_ASSERT_FALSE(days[1].onset_clock_min.has_value);
    TEST_ASSERT_EQUAL_STRING("", days[1].quality);
    TEST_ASSERT_EQUAL_STRING("OK", days[0].quality);
    TEST_ASSERT_TRUE(fabs(days[0].onset_clock_min.value - 60.0) < 1e-9);
}

static void test_today_older_and_future_records_are_excluded(void) {
    add_night(2, "2026-11-28", 60, "OK", "0.1.0");
    add_night(3, "2026-11-20", 60, "OK", "0.1.0");
    add_night(4, "2026-11-29", 60, "OK", "0.1.0");
    add_night(5, "2026-11-27", 60, "OK", "0.1.0");
    sql("UPDATE session SET end_ms=(SELECT end_ms+1 FROM session WHERE id=1) WHERE id=5;");
    load();
    for (size_t i = 0; i < NK_DATA_ONSET_HISTORY_DAYS; ++i) {
        TEST_ASSERT_EQUAL_INT64(0, days[i].session_id);
    }
}

static void test_latest_finished_session_and_tie_break(void) {
    add_night(2, "2026-11-27", 60, "OK", "0.1.0");
    add_night(3, "2026-11-27", 120, "INSUFFICIENT", "0.1.0");
    add_night(4, "2026-11-27", 180, "OK", "0.1.0");
    sql("UPDATE session SET end_ms=NULL WHERE id=4;");
    load();
    TEST_ASSERT_EQUAL_INT64(3, days[0].session_id);
    TEST_ASSERT_EQUAL_STRING("INSUFFICIENT", days[0].quality);
    sql("UPDATE session SET end_ms=end_ms+1000 WHERE id=2;");
    load();
    TEST_ASSERT_EQUAL_INT64(2, days[0].session_id);
}

static void test_versions_unanalyzed_failed_and_unknown_onset(void) {
    add_night(2, "2026-11-27", 60, "OK", "0.1.0");
    add_night(3, "2026-11-27", 120, "OK", "old");
    add_night(4, "2026-11-26", 60, "OK", NULL);
    add_night(5, "2026-11-25", 60, "FAILED", "0.1.0");
    add_night(6, "2026-11-24", 60, "OK", "0.1.0");
    sql("UPDATE night_result SET onset_ms=NULL,final_wake_ms=NULL WHERE session_id=6;");
    load();
    TEST_ASSERT_EQUAL_INT64(3, days[0].session_id);
    TEST_ASSERT_EQUAL_STRING("", days[0].quality);
    TEST_ASSERT_FALSE(days[0].onset_clock_min.has_value);
    TEST_ASSERT_EQUAL_STRING("", days[1].quality);
    TEST_ASSERT_EQUAL_STRING("FAILED", days[2].quality);
    TEST_ASSERT_FALSE(days[2].onset_clock_min.has_value);
    TEST_ASSERT_EQUAL_STRING("OK", days[3].quality);
    TEST_ASSERT_FALSE(days[3].onset_clock_min.has_value);
}

static void test_own_timezone_midnight_and_fractional_minute(void) {
    add_night(2, "2026-11-27", 0, "OK", "0.1.0");
    add_night(3, "2026-11-26", 60, "OK", "0.1.0");
    sql("UPDATE session SET tz_min=540 WHERE id=1;"
        "UPDATE session SET tz_min=-120 WHERE id=3;"
        "UPDATE night_result SET onset_ms=onset_ms+30000 WHERE session_id=3;");
    load();
    TEST_ASSERT_TRUE(days[0].onset_clock_min.has_value);
    TEST_ASSERT_TRUE(fabs(days[0].onset_clock_min.value) < 1e-9);
    TEST_ASSERT_TRUE(fabs(days[1].onset_clock_min.value - 1380.5) < 1e-9);
}

static void test_missing_dates_use_end_time_and_timezone(void) {
    add_night(2, "2026-11-27", 60, "OK", "0.1.0");
    sql("UPDATE session SET night_date=NULL WHERE id=2;"
        "UPDATE session SET night_date=NULL,end_ms=start_ms-1800000,tz_min=60,"
        "start_ms=start_ms-3600000 WHERE id=1;");
    load();
    TEST_ASSERT_EQUAL_INT64(2, days[0].session_id);
}

static void test_leap_day_and_year_boundary(void) {
    sql("DELETE FROM session;");
    add_night(1, "2024-03-01", 0, "OK", NULL);
    add_night(2, "2024-02-29", 60, "OK", "0.1.0");
    add_night(3, "2024-02-23", 120, "OK", "0.1.0");
    load();
    TEST_ASSERT_EQUAL_INT64(2, days[0].session_id);
    TEST_ASSERT_EQUAL_INT64(3, days[6].session_id);
    sql("DELETE FROM session;");
    add_night(1, "2026-01-01", 0, "OK", NULL);
    add_night(2, "2025-12-31", 60, "OK", "0.1.0");
    load();
    TEST_ASSERT_EQUAL_INT64(2, days[0].session_id);
}

static void test_invalid_records_preserve_output(void) {
    add_night(2, "2026-11-27", 60, "OK", "0.1.0");
    const char *changes[] = {"UPDATE session SET night_date='2026-02-29' WHERE id=1;",
                             "UPDATE session SET tz_min=841 WHERE id=1;",
                             "UPDATE session SET tz_min=841 WHERE id=2;",
                             "UPDATE session SET start_ms=end_ms+1 WHERE id=2;",
                             "UPDATE night_result SET onset_ms=-1 WHERE session_id=2;",
                             "UPDATE night_result SET final_wake_ms=NULL WHERE session_id=2;",
                             "UPDATE night_result SET quality='bad' WHERE session_id=2;"};
    sql("PRAGMA ignore_check_constraints=ON;");
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        sql("SAVEPOINT test_case;");
        sql(changes[i]);
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_onset_history_get(data, 1, "0.1.0", days));
        TEST_ASSERT_EQUAL_INT64(777, days[0].session_id);
        sql("ROLLBACK TO test_case; RELEASE test_case;");
    }
}

static void test_caller_transaction_and_no_writes(void) {
    sql("BEGIN;");
    add_night(2, "2026-11-27", 60, "OK", "0.1.0");
    int changes = sqlite3_total_changes(data->database);
    load();
    TEST_ASSERT_EQUAL_INT64(2, days[0].session_id);
    TEST_ASSERT_EQUAL_INT(changes, sqlite3_total_changes(data->database));
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    sql("ROLLBACK;");
    load();
    TEST_ASSERT_EQUAL_INT64(0, days[0].session_id);
}

static void test_invalid_arguments_unfinished_and_database_error(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_onset_history_get(NULL, 1, "0.1.0", days));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_onset_history_get(data, 1, NULL, days));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_onset_history_get(data, 1, "", days));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_onset_history_get(data, 1, "0.1.0", NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_onset_history_get(data, 99, "0.1.0", days));
    sql("UPDATE session SET end_ms=NULL WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING,
                          nk_data_onset_history_get(data, 1, "0.1.0", days));
    sql("DROP TABLE night_result;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_onset_history_get(data, 1, "0.1.0", days));
    TEST_ASSERT_EQUAL_INT64(777, days[0].session_id);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_calendar_slots_and_missing_days);
    RUN_TEST(test_today_older_and_future_records_are_excluded);
    RUN_TEST(test_latest_finished_session_and_tie_break);
    RUN_TEST(test_versions_unanalyzed_failed_and_unknown_onset);
    RUN_TEST(test_own_timezone_midnight_and_fractional_minute);
    RUN_TEST(test_missing_dates_use_end_time_and_timezone);
    RUN_TEST(test_leap_day_and_year_boundary);
    RUN_TEST(test_invalid_records_preserve_output);
    RUN_TEST(test_caller_transaction_and_no_writes);
    RUN_TEST(test_invalid_arguments_unfinished_and_database_error);
    return UNITY_END();
}
