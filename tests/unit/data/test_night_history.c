#include "data_internal.h"
#include "data_night_history.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB   "nk_night_history_test.db"
#define NK_TEST_KEY  "night-history-unit-test-key"
#define NK_TEST_ALGO "0.1.0"

static nk_data *data;
static nk_data *writer;
static nk_data_night_history *history;
static int trace_result;

void setUp(void);
void tearDown(void);

static void sql(const char *value) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, value, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static int64_t scalar(const char *value) {
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_prepare_v2(data->database, value, -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    int64_t result = sqlite3_column_int64(statement, 0);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
    return result;
}

static void remove_files(void) {
    const char *paths[] = {NK_TEST_DB, NK_TEST_DB "-wal", NK_TEST_DB "-shm"};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        if (remove(paths[i]) != 0 && errno != ENOENT) {
            TEST_FAIL_MESSAGE("Could not remove test database");
        }
    }
}

static void add_night(int id, const char *date, const char *quality, const char *version) {
    int failed = strcmp(quality, "FAILED") == 0;
    int insufficient = strcmp(quality, "INSUFFICIENT") == 0;
    char command[1024];
    /* この補助関数への文字列はテスト内の固定値だけ。製品APIはバインド変数を使う。 */
    int count = snprintf(command, sizeof(command),
                         "INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,"
                         "light_used,placement,night_date,end_reason,app_ver,algo_ver) "
                         "VALUES(%d,CAST(strftime('%%s','%s') AS INTEGER)*1000,"
                         "CAST(strftime('%%s','%s') AS INTEGER)*1000+10800000,0,420,0,0,'OK',"
                         "'%s','USER_STOP','test','capture-test');",
                         id, date, date, date);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    sql(command);
    count = snprintf(command, sizeof(command),
                     "WITH RECURSIVE indices(idx) AS (VALUES(0) UNION ALL SELECT idx+1 "
                     "FROM indices WHERE idx<359) "
                     "INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,posture,flags) "
                     "SELECT %d,idx,%d,0,%s,0,%u FROM indices;"
                     "INSERT INTO event(session_id,t_ms,dur_ms,type,reason) "
                     "SELECT id,start_ms,0,'USER','owned reason' FROM session WHERE id=%d;",
                     id, failed ? 0 : 1, failed ? "NULL" : "0",
                     failed         ? (unsigned int)NK_EPF_GAP_ACC
                     : insufficient ? (unsigned int)NK_EPF_OFFBED
                                    : 0U,
                     id);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    sql(command);
    if (version == NULL) {
        return;
    }
    count = snprintf(command, sizeof(command), "SELECT start_ms FROM session WHERE id=%d;", id);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    int64_t start = scalar(command);
    nk_data_night_result record = {.session_id = id,
                                   .computed_ms = start + 10800001,
                                   .valid_min = failed ? 0.0 : 180.0,
                                   .tib_min = failed ? 0.0 : 180.0,
                                   .unknown_min = failed ? 180.0 : 0.0};
    TEST_ASSERT_TRUE(strlen(version) < sizeof(record.algo_ver));
    TEST_ASSERT_TRUE(strlen(quality) < sizeof(record.quality));
    strcpy(record.algo_ver, version);
    strcpy(record.quality, quality);
    record.reasons = failed ? (1U << 3) : insufficient ? (1U << 7) : (1U << 1);
    if (!failed) {
        strcpy(record.confidence, insufficient ? "LOW" : "HIGH");
        strcpy(record.stage_confidence, "LOW");
        record.has_sleep_interval = 1;
        record.onset_ms = start;
        record.final_wake_ms = start + 10800000;
        record.stage_count = 360;
        memset(record.hypnogram, 3, record.stage_count);
        record.metrics[NK_NIGHT_TST] = (nk_optional_double){1, 180.0};
        record.metrics[NK_NIGHT_SOL] = (nk_optional_double){1, 0.0};
        record.metrics[NK_NIGHT_WASO] = (nk_optional_double){1, 0.0};
        record.metrics[NK_NIGHT_SE] = (nk_optional_double){1, 1.0};
        record.metrics[NK_NIGHT_DEEP] = (nk_optional_double){1, 180.0};
        record.metrics[NK_NIGHT_LIGHT] = (nk_optional_double){1, 0.0};
        record.metrics[NK_NIGHT_WAKE] = (nk_optional_double){1, 0.0};
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_data_night_result_save(data, &record),
                                  nk_data_last_error(data));
}

static void seed(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    add_night(1, "2026-11-28", "OK", NK_TEST_ALGO);
}

void setUp(void) {
    data = NULL;
    writer = NULL;
    history = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed();
}

void tearDown(void) {
    nk_data_night_history_free(history);
    history = NULL;
    if (writer != NULL) {
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(writer));
        writer = NULL;
    }
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
    remove_files();
}

static void load(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK,
                                  nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history),
                                  nk_data_last_error(data));
}

static void test_current_night_and_owned_measurement(void) {
    load();
    TEST_ASSERT_EQUAL_INT64(1, history->anchor_session_id);
    TEST_ASSERT_EQUAL_STRING("2026-11-28", history->anchor_date);
    TEST_ASSERT_EQUAL_INT(1, history->night_count);
    TEST_ASSERT_EQUAL_INT(1, history->recorded_nights);
    TEST_ASSERT_EQUAL_INT(0, history->nights[0].days_ago);
    TEST_ASSERT_EQUAL_INT(360, history->nights[0].result.stage_count);
    TEST_ASSERT_EQUAL_INT(360, history->nights[0].measurement->epoch_count);
    TEST_ASSERT_EQUAL_INT(1, history->nights[0].measurement->event_count);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_STRING("owned reason", history->nights[0].measurement->events[0].reason);
}

static void test_calendar_gaps_and_older_recorded_nights(void) {
    add_night(2, "2026-11-27", "OK", NK_TEST_ALGO);
    add_night(3, "2026-11-22", "OK", NK_TEST_ALGO);
    add_night(4, "2026-11-01", "INSUFFICIENT", NK_TEST_ALGO);
    load();
    TEST_ASSERT_EQUAL_INT(4, history->night_count);
    TEST_ASSERT_EQUAL_INT(1, history->nights[1].days_ago);
    TEST_ASSERT_EQUAL_INT(6, history->nights[2].days_ago);
    TEST_ASSERT_EQUAL_INT(27, history->nights[3].days_ago);
}

static void test_fourteen_record_limit_and_total_day_count(void) {
    for (int i = 1; i <= 15; ++i) {
        char date[11];
        int count = snprintf(date, sizeof(date), "2026-11-%02d", 28 - i);
        TEST_ASSERT_EQUAL_INT(10, count);
        add_night(100 + i, date, "OK", NK_TEST_ALGO);
    }
    load();
    TEST_ASSERT_EQUAL_INT(14, history->night_count);
    TEST_ASSERT_EQUAL_INT(16, history->recorded_nights);
    TEST_ASSERT_EQUAL_INT(13, history->nights[13].days_ago);
}

static void test_daily_representative_and_unanalyzed_latest(void) {
    add_night(2, "2026-11-27", "OK", NK_TEST_ALGO);
    add_night(3, "2026-11-27", "INSUFFICIENT", NK_TEST_ALGO);
    load();
    TEST_ASSERT_EQUAL_INT(2, history->night_count);
    TEST_ASSERT_EQUAL_INT64(3, history->nights[1].result.session_id);
    nk_data_night_history_free(history);
    history = NULL;
    add_night(4, "2026-11-27", "OK", NULL);
    load();
    TEST_ASSERT_EQUAL_INT(1, history->night_count);
    TEST_ASSERT_EQUAL_INT(2, history->recorded_nights);
}

static void test_failed_insufficient_and_other_version(void) {
    add_night(2, "2026-11-27", "INSUFFICIENT", NK_TEST_ALGO);
    add_night(3, "2026-11-26", "FAILED", NK_TEST_ALGO);
    add_night(4, "2026-11-25", "OK", "old");
    load();
    TEST_ASSERT_EQUAL_INT(3, history->night_count);
    TEST_ASSERT_EQUAL_INT(4, history->recorded_nights);
    TEST_ASSERT_EQUAL_STRING("INSUFFICIENT", history->nights[1].result.quality);
    TEST_ASSERT_EQUAL_STRING("FAILED", history->nights[2].result.quality);
    TEST_ASSERT_EQUAL_INT(0, history->nights[2].result.stage_count);
    TEST_ASSERT_EQUAL_INT(360, history->nights[2].measurement->epoch_count);
}

static void test_future_and_running_records_are_excluded(void) {
    add_night(2, "2026-11-29", "OK", NK_TEST_ALGO);
    add_night(3, "2026-11-28", "OK", NK_TEST_ALGO);
    add_night(4, "2026-11-27", "OK", NK_TEST_ALGO);
    add_night(5, "2026-11-26", "OK", NK_TEST_ALGO);
    sql("UPDATE session SET end_ms=NULL WHERE id=4;"
        "UPDATE session SET end_ms=(SELECT end_ms+1 FROM session WHERE id=1) WHERE id=5;");
    load();
    TEST_ASSERT_EQUAL_INT(1, history->night_count);
    TEST_ASSERT_EQUAL_INT(1, history->recorded_nights);
}

static void test_no_matching_analysis_is_successful_empty_history(void) {
    sql("UPDATE night_result SET algo_ver='old';");
    load();
    TEST_ASSERT_EQUAL_INT(0, history->night_count);
    TEST_ASSERT_EQUAL_INT(1, history->recorded_nights);
}

static void test_read_only_and_caller_transaction(void) {
    sql("BEGIN; UPDATE event SET reason='pending';");
    int changes = sqlite3_total_changes(data->database);
    load();
    TEST_ASSERT_EQUAL_INT(changes, sqlite3_total_changes(data->database));
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    sql("ROLLBACK;");
    TEST_ASSERT_EQUAL_STRING("pending", history->nights[0].measurement->events[0].reason);
}

static void test_invalid_later_night_and_partial_cleanup(void) {
    add_night(2, "2026-11-27", "OK", NK_TEST_ALGO);
    sql("UPDATE epoch SET breath_q=2 WHERE session_id=2 AND idx=10;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history));
    TEST_ASSERT_NULL(history);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
    sql("UPDATE epoch SET breath_q=NULL; UPDATE night_result SET hypnogram=NULL WHERE "
        "session_id=2;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history));
    TEST_ASSERT_NULL(history);
}

static void test_missing_dates_and_leap_day(void) {
    sql("DELETE FROM event; DELETE FROM epoch; DELETE FROM session;");
    add_night(1, "2024-03-01", "OK", NK_TEST_ALGO);
    add_night(2, "2024-02-29", "OK", NK_TEST_ALGO);
    sql("UPDATE session SET night_date=NULL;");
    load();
    TEST_ASSERT_EQUAL_STRING("2024-03-01", history->anchor_date);
    TEST_ASSERT_EQUAL_INT(1, history->nights[1].days_ago);
    TEST_ASSERT_EQUAL_STRING("2024-02-29", history->nights[1].night_date);
}

static void test_invalid_arguments_and_database_errors(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_night_history_load(NULL, 1, NK_TEST_ALGO, &history));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_history_load(data, 1, NULL, &history));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_history_load(data, 1, "", &history));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_night_history_load(data, 99, NK_TEST_ALGO, &history));
    load();
    nk_data_night_history *original = history;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history));
    TEST_ASSERT_EQUAL_PTR(original, history);
    nk_data_night_history_free(history);
    history = NULL;
    sql("UPDATE session SET night_date='2026-02-29' WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history));
    sql("UPDATE session SET end_ms=NULL WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history));
    sql("UPDATE session SET end_ms=start_ms+10800000,night_date='2026-11-28' WHERE id=1;"
        "DROP TABLE epoch;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE,
                          nk_data_night_history_load(data, 1, NK_TEST_ALGO, &history));
    TEST_ASSERT_NULL(history);
}

static int trace(unsigned int type, void *context, void *statement, void *unused) {
    (void)context;
    (void)unused;
    if (type == SQLITE_TRACE_STMT &&
        strstr(sqlite3_sql((sqlite3_stmt *)statement), "WITH dated AS") != NULL) {
        trace_result = sqlite3_exec(
            writer->database, "UPDATE night_result SET algo_ver='changed'; DELETE FROM event;",
            NULL, NULL, NULL);
    }
    return 0;
}

static void test_one_snapshot_across_all_readers(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed();
    add_night(2, "2026-11-27", "OK", NK_TEST_ALGO);
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_data_open(&writer, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    trace_result = -1;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_trace_v2(data->database, SQLITE_TRACE_STMT, trace, NULL));
    load();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_trace_v2(data->database, 0, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, trace_result);
    TEST_ASSERT_EQUAL_INT(2, history->night_count);
    TEST_ASSERT_EQUAL_INT(1, history->nights[1].measurement->event_count);
    TEST_ASSERT_EQUAL_STRING(NK_TEST_ALGO, history->nights[1].result.algo_ver);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM event;"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_current_night_and_owned_measurement);
    RUN_TEST(test_calendar_gaps_and_older_recorded_nights);
    RUN_TEST(test_fourteen_record_limit_and_total_day_count);
    RUN_TEST(test_daily_representative_and_unanalyzed_latest);
    RUN_TEST(test_failed_insufficient_and_other_version);
    RUN_TEST(test_future_and_running_records_are_excluded);
    RUN_TEST(test_no_matching_analysis_is_successful_empty_history);
    RUN_TEST(test_read_only_and_caller_transaction);
    RUN_TEST(test_invalid_later_night_and_partial_cleanup);
    RUN_TEST(test_missing_dates_and_leap_day);
    RUN_TEST(test_invalid_arguments_and_database_errors);
    RUN_TEST(test_one_snapshot_across_all_readers);
    return UNITY_END();
}
