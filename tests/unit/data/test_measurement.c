#include "data_internal.h"
#include "data_measurement.h"
#include "quality.h"
#include "unity.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB  "nk_measurement_api_test.db"
#define NK_TEST_KEY "measurement-unit-test-key"

static nk_data *data;
static nk_data *writer;
static nk_data_measurement *measurement;
static int trace_result;

void setUp(void);
void tearDown(void);

static void sql(const char *value) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, value, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static void remove_files(void) {
    const char *paths[] = {NK_TEST_DB, NK_TEST_DB "-wal", NK_TEST_DB "-shm"};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        if (remove(paths[i]) != 0 && errno != ENOENT) {
            TEST_FAIL_MESSAGE("Could not remove test database");
        }
    }
}

static void seed(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,alarm_ms,mic_used,"
        "light_used,placement,night_date,end_reason,app_ver,algo_ver) VALUES"
        "(1,1000,91001,540,420,100000,1,1,'bedside','2026-11-28','USER_STOP','test','0.1.0'),"
        "(2,1000,NULL,540,420,NULL,0,0,NULL,NULL,NULL,'test','test');");
    nk_epoch_record epoch = {.session_id = 1,
                             .idx = 0,
                             .acc_cov = 1.0,
                             .mic_cov = 0.9,
                             .move_n = {1, 0},
                             .move_mg = {1, 0.0},
                             .micro_mg = {1, 1.5},
                             .posture = {1, 0},
                             .snd_db_mean = {1, -20.0},
                             .snd_db_p95 = {1, -10.0},
                             .snore_s = {1, 0},
                             .breath_bpm = {1, 12.0},
                             .breath_q = {1, 0.8},
                             .lux = {1, 10.0}};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_epoch_insert(data, &epoch));
    epoch.idx = 2;
    epoch.flags = NK_EPF_MIC_BUSY;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_epoch_insert(data, &epoch));
    nk_event_record event = {.session_id = 1,
                             .t_ms = 61000,
                             .dur_ms = 10,
                             .type = NK_EVENT_USER,
                             .reason = "後のイベント"};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_event_insert(data, &event));
    event.t_ms = 1000;
    event.type = NK_EVENT_SOUND_START;
    event.value = (nk_optional_double){1, 0.0};
    event.reason = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_event_insert(data, &event));
    event.type = NK_EVENT_SOUND_STOP;
    event.value.has_value = 0;
    event.reason = "";
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_event_insert(data, &event));
}

void setUp(void) {
    data = NULL;
    writer = NULL;
    measurement = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed();
}

void tearDown(void) {
    nk_data_measurement_free(measurement);
    measurement = NULL;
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
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_data_measurement_load(data, 1, &measurement),
                                  nk_data_last_error(data));
}

static void test_session_epochs_gaps_and_events(void) {
    load();
    TEST_ASSERT_EQUAL_INT64(1000, measurement->start_ms);
    TEST_ASSERT_EQUAL_INT64(91001, measurement->end_ms);
    TEST_ASSERT_EQUAL_INT(540, measurement->tz_min);
    TEST_ASSERT_EQUAL_INT(420, measurement->target_sleep_min);
    TEST_ASSERT_TRUE(measurement->has_alarm_ms);
    TEST_ASSERT_EQUAL_INT64(100000, measurement->alarm_ms);
    TEST_ASSERT_EQUAL_STRING("2026-11-28", measurement->night_date);
    TEST_ASSERT_EQUAL_STRING("bedside", measurement->placement);
    TEST_ASSERT_EQUAL_STRING("test", measurement->app_ver);
    TEST_ASSERT_EQUAL_STRING("0.1.0", measurement->algo_ver);
    TEST_ASSERT_EQUAL_INT(NK_SESSION_END_USER_STOP, measurement->end_reason);
    TEST_ASSERT_EQUAL_INT(4, measurement->epoch_count);
    for (size_t i = 0; i < measurement->epoch_count; ++i) {
        TEST_ASSERT_EQUAL_INT64(1, measurement->epochs[i].session_id);
        TEST_ASSERT_EQUAL_INT((int)i, measurement->epochs[i].idx);
    }
    TEST_ASSERT_TRUE(measurement->epochs[0].move_n.has_value);
    TEST_ASSERT_EQUAL_INT(0, measurement->epochs[0].move_n.value);
    TEST_ASSERT_TRUE(fabs((-20.0) - (measurement->epochs[0].snd_db_mean.value)) < 1e-9);
    TEST_ASSERT_TRUE(fabs((12.0) - (measurement->epochs[0].breath_bpm.value)) < 1e-9);
    TEST_ASSERT_EQUAL_UINT(NK_EPF_GAP_ACC | NK_EPF_GAP_MIC, measurement->epochs[1].flags);
    TEST_ASSERT_FALSE(measurement->epochs[1].move_n.has_value);
    TEST_ASSERT_TRUE(fabs((0.0) - (measurement->epochs[1].acc_cov)) < 1e-9);
    TEST_ASSERT_EQUAL_UINT(NK_EPF_MIC_BUSY, measurement->epochs[2].flags);
    TEST_ASSERT_EQUAL_INT(3, measurement->event_count);
    TEST_ASSERT_EQUAL_INT(NK_EVENT_SOUND_START, measurement->events[0].type);
    TEST_ASSERT_NULL(measurement->events[0].reason);
    TEST_ASSERT_TRUE(measurement->events[0].value.has_value);
    TEST_ASSERT_TRUE(fabs((0.0) - (measurement->events[0].value.value)) < 1e-9);
    TEST_ASSERT_EQUAL_INT(NK_EVENT_SOUND_STOP, measurement->events[1].type);
    TEST_ASSERT_EQUAL_STRING("", measurement->events[1].reason);
    TEST_ASSERT_EQUAL_STRING("後のイベント", measurement->events[2].reason);
}

static void test_snapshot_survives_database_close(void) {
    load();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_STRING("後のイベント", measurement->events[2].reason);
    TEST_ASSERT_TRUE(fabs((1.5) - (measurement->epochs[0].micro_mg.value)) < 1e-9);
}

static void test_missing_unfinished_and_invalid_arguments(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_measurement_load(data, 999, &measurement));
    TEST_ASSERT_NULL(measurement);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING,
                          nk_data_measurement_load(data, 2, &measurement));
    TEST_ASSERT_NULL(measurement);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_measurement_load(NULL, 1, &measurement));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_measurement_load(data, 0, &measurement));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_measurement_load(data, 1, NULL));
    load();
    nk_data_measurement *original = measurement;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_measurement_load(data, 1, &measurement));
    TEST_ASSERT_EQUAL_PTR(original, measurement);
}

static void test_bad_session_fields(void) {
    const char *changes[] = {"end_ms=999",
                             "end_ms=50401001",
                             "tz_min=841",
                             "mic_used=2",
                             "target_sleep_min=4294967296",
                             "end_reason='unknown'",
                             "alarm_ms=-1",
                             "night_date='2026-02-29'",
                             "placement=printf('%064d',0)"};
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        sql("SAVEPOINT test_case;");
        char command[256];
        int count =
            snprintf(command, sizeof(command), "UPDATE session SET %s WHERE id=1;", changes[i]);
        TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
        sql(command);
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_measurement_load(data, 1, &measurement));
        TEST_ASSERT_NULL(measurement);
        TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
        sql("ROLLBACK TO test_case; RELEASE test_case;");
    }
}

static void test_bad_epoch_fields(void) {
    const char *changes[] = {"idx=4",      "idx=-1",    "acc_cov=1.1", "mic_cov='invalid'",
                             "move_n=31",  "posture=2", "move_mg=-1",  "breath_q=1.1",
                             "snore_s=31", "flags=-1",  "lux=1e999"};
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        sql("SAVEPOINT test_case;");
        char command[256];
        int count =
            snprintf(command, sizeof(command), "UPDATE epoch SET %s WHERE idx=0;", changes[i]);
        TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
        sql(command);
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_measurement_load(data, 1, &measurement));
        TEST_ASSERT_NULL(measurement);
        sql("ROLLBACK TO test_case; RELEASE test_case;");
    }
}

static void test_bad_event_fields_and_partial_cleanup(void) {
    const char *changes[] = {"t_ms=999",
                             "t_ms=91002",
                             "dur_ms=-1",
                             "type='unknown'",
                             "value=1e999",
                             "reason=printf('%01024d',0)",
                             "type='ALARM',value=1.5",
                             "type='SOUND_START',value=2147483648"};
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        sql("SAVEPOINT test_case;");
        char command[256];
        int count =
            snprintf(command, sizeof(command), "UPDATE event SET %s WHERE id=1;", changes[i]);
        TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
        sql(command);
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_measurement_load(data, 1, &measurement));
        TEST_ASSERT_NULL(measurement);
        sql("ROLLBACK TO test_case; RELEASE test_case;");
    }
}

static void test_empty_session_and_full_fourteen_hours(void) {
    sql("DELETE FROM event; DELETE FROM epoch; UPDATE session SET end_ms=start_ms,"
        "alarm_ms=NULL,placement=NULL,night_date=NULL,mic_used=0 WHERE id=1;");
    load();
    TEST_ASSERT_EQUAL_INT(0, measurement->epoch_count);
    TEST_ASSERT_NULL(measurement->epochs);
    TEST_ASSERT_EQUAL_INT(0, measurement->event_count);
    TEST_ASSERT_NULL(measurement->events);
    TEST_ASSERT_FALSE(measurement->has_alarm_ms);
    TEST_ASSERT_EQUAL_STRING("", measurement->night_date);
    nk_data_measurement_free(measurement);
    measurement = NULL;
    sql("UPDATE session SET end_ms=start_ms+50400000 WHERE id=1;");
    load();
    TEST_ASSERT_EQUAL_INT(1680, measurement->epoch_count);
    TEST_ASSERT_EQUAL_UINT(NK_EPF_GAP_ACC, measurement->epochs[1679].flags);
}

static void test_caller_transaction_and_database_errors(void) {
    sql("BEGIN; UPDATE session SET placement='pending' WHERE id=1;");
    load();
    TEST_ASSERT_EQUAL_STRING("pending", measurement->placement);
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    nk_data_measurement_free(measurement);
    measurement = NULL;
    sql("ROLLBACK; DROP TABLE event;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_measurement_load(data, 1, &measurement));
    TEST_ASSERT_NULL(measurement);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
}

static void test_loading_does_not_write_and_feeds_quality(void) {
    int changes = sqlite3_total_changes(data->database);
    load();
    TEST_ASSERT_EQUAL_INT(changes, sqlite3_total_changes(data->database));
    nk_analysis_quality_input input = {.start_ms = measurement->start_ms,
                                       .end_ms = measurement->end_ms,
                                       .mic_used = measurement->mic_used,
                                       .end_reason = measurement->end_reason,
                                       .epochs = measurement->epochs,
                                       .epoch_count = measurement->epoch_count};
    nk_analysis_quality_result quality;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&input, &quality));
    TEST_ASSERT_EQUAL_INT64(60000, quality.valid_ms);
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_FAILED, quality.quality);
    TEST_ASSERT_TRUE(quality.reasons & NK_ANALYSIS_Q03);
    TEST_ASSERT_TRUE(quality.reasons & NK_ANALYSIS_Q08);
}

static void test_contiguous_three_hours_and_missing_run(void) {
    sql("DELETE FROM epoch; DELETE FROM event; UPDATE session SET end_ms=10801000,mic_used=0 WHERE "
        "id=1;"
        "WITH RECURSIVE indices(idx) AS (VALUES(0) UNION ALL SELECT idx+1 FROM indices WHERE "
        "idx<359) "
        "INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,posture,flags) "
        "SELECT 1,idx,1.0,0.0,0,0,0 FROM indices;");
    load();
    nk_analysis_quality_input input = {.start_ms = measurement->start_ms,
                                       .end_ms = measurement->end_ms,
                                       .mic_used = measurement->mic_used,
                                       .end_reason = measurement->end_reason,
                                       .epochs = measurement->epochs,
                                       .epoch_count = measurement->epoch_count};
    nk_analysis_quality_result quality;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&input, &quality));
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_OK, quality.quality);
    TEST_ASSERT_EQUAL_UINT(NK_ANALYSIS_Q01, quality.reasons);
    TEST_ASSERT_EQUAL_INT64(10800000, quality.valid_ms);
    nk_data_measurement_free(measurement);
    measurement = NULL;
    sql("DELETE FROM epoch WHERE idx IN (100,101);");
    load();
    input.epochs = measurement->epochs;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&input, &quality));
    TEST_ASSERT_TRUE(quality.reasons & NK_ANALYSIS_Q04);
    TEST_ASSERT_EQUAL_INT64(10740000, quality.valid_ms);
}

static void test_event_capacity_is_not_silently_truncated(void) {
    sql("DELETE FROM event; WITH RECURSIVE indices(idx) AS "
        "(VALUES(0) UNION ALL SELECT idx+1 FROM indices WHERE idx<65536) "
        "INSERT INTO event(session_id,t_ms,dur_ms,type) SELECT 1,1000,0,'USER' FROM indices;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_measurement_load(data, 1, &measurement));
    TEST_ASSERT_NULL(measurement);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
}

static int trace(unsigned int type, void *context, void *statement, void *unused) {
    (void)context;
    (void)unused;
    if (type == SQLITE_TRACE_STMT &&
        strstr(sqlite3_sql((sqlite3_stmt *)statement), "SELECT COUNT(*) FROM event") != NULL) {
        trace_result = sqlite3_exec(
            writer->database, "DELETE FROM event; UPDATE session SET placement='new' WHERE id=1;",
            NULL, NULL, NULL);
    }
    return 0;
}

static void test_one_snapshot_despite_other_connection_commit(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed();
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_data_open(&writer, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    trace_result = -1;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_trace_v2(data->database, SQLITE_TRACE_STMT, trace, NULL));
    load();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_trace_v2(data->database, 0, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, trace_result);
    TEST_ASSERT_EQUAL_INT(3, measurement->event_count);
    TEST_ASSERT_EQUAL_STRING("bedside", measurement->placement);
    nk_data_measurement_free(measurement);
    measurement = NULL;
    load();
    TEST_ASSERT_EQUAL_INT(0, measurement->event_count);
    TEST_ASSERT_EQUAL_STRING("new", measurement->placement);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_session_epochs_gaps_and_events);
    RUN_TEST(test_snapshot_survives_database_close);
    RUN_TEST(test_missing_unfinished_and_invalid_arguments);
    RUN_TEST(test_bad_session_fields);
    RUN_TEST(test_bad_epoch_fields);
    RUN_TEST(test_bad_event_fields_and_partial_cleanup);
    RUN_TEST(test_empty_session_and_full_fourteen_hours);
    RUN_TEST(test_caller_transaction_and_database_errors);
    RUN_TEST(test_loading_does_not_write_and_feeds_quality);
    RUN_TEST(test_contiguous_three_hours_and_missing_run);
    RUN_TEST(test_event_capacity_is_not_silently_truncated);
    RUN_TEST(test_one_snapshot_despite_other_connection_commit);
    return UNITY_END();
}
