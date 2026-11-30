#include "data_feedback.h"
#include "data_internal.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB  "nk_feedback_api_test.db"
#define NK_TEST_KEY "feedback-unit-test-key"

static nk_data *data;
static nk_data_feedback record;
static nk_data_feedback loaded;
static nk_data_feedback_state state;
static nk_data_feedback_state history[NK_DATA_FEEDBACK_RULES];
static int found;

void setUp(void);
void tearDown(void);

static void sql(const char *text) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, text, NULL, NULL, NULL),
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
    sql("INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "app_ver,algo_ver) VALUES(1,1000,2000,540,420,0,0,'test','test'),"
        "(2,3000,4000,540,420,0,0,'test','test'),(3,5000,NULL,540,420,0,0,'test','test');");
}

void setUp(void) {
    data = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed();
    record = (nk_data_feedback){.session_id = 1,
                                .night_date = "2026-11-28",
                                .rule = 1,
                                .algo_ver = "0.1.0",
                                .generated_ms = 2000,
                                .values_json = "{\"n\":3}",
                                .message_json = "{\"title\":\"ねむのき\",\"body\":\"確認\"}",
                                .action_json = "{\"type\":\"SET_REMINDER\",\"confirm\":true}"};
    loaded = (nk_data_feedback){.session_id = 999};
    state = (nk_data_feedback_state){.shown = {1, 999}};
    memset(history, 0, sizeof(history));
    found = 123;
}

void tearDown(void) {
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
    remove_files();
}

static void save(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_data_feedback_save(data, &record),
                                  nk_data_last_error(data));
}

static void load(void) {
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_get(data, record.session_id, record.rule, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT(1, found);
}

static void mark(nk_data_feedback_operation operation, int64_t at_ms) {
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_mark(data, record.session_id, record.rule, operation, at_ms));
}

static void test_round_trip_and_absent_action(void) {
    save();
    load();
    TEST_ASSERT_EQUAL_STRING(record.night_date, loaded.night_date);
    TEST_ASSERT_EQUAL_STRING(record.algo_ver, loaded.algo_ver);
    TEST_ASSERT_EQUAL_STRING(record.values_json, loaded.values_json);
    TEST_ASSERT_EQUAL_STRING(record.message_json, loaded.message_json);
    TEST_ASSERT_EQUAL_STRING(record.action_json, loaded.action_json);
    TEST_ASSERT_EQUAL_INT64(2000, loaded.generated_ms);
    TEST_ASSERT_FALSE(state.shown.has_value);
    TEST_ASSERT_FALSE(state.closed.has_value);
    TEST_ASSERT_FALSE(state.applied.has_value);
    record.action_json[0] = '\0';
    save();
    load();
    TEST_ASSERT_EQUAL_STRING("", loaded.action_json);
}

static void test_regeneration_preserves_history_and_rejects_stale(void) {
    record.rule = 11;
    record.variant = 1;
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 2100);
    mark(NK_DATA_FEEDBACK_CLOSED, 2200);
    mark(NK_DATA_FEEDBACK_APPLIED, 2300);
    record.variant = 2;
    record.generated_ms = 3000;
    strcpy(record.algo_ver, "0.2.0");
    strcpy(record.message_json, "{\"body\":\"再分析\"}");
    save();
    load();
    TEST_ASSERT_EQUAL_INT(2, loaded.variant);
    TEST_ASSERT_EQUAL_STRING("0.2.0", loaded.algo_ver);
    TEST_ASSERT_EQUAL_STRING(record.message_json, loaded.message_json);
    TEST_ASSERT_EQUAL_INT64(2100, state.shown.value);
    TEST_ASSERT_EQUAL_INT64(2200, state.closed.value);
    TEST_ASSERT_EQUAL_INT64(2300, state.applied.value);
    record.generated_ms = 2999;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
    load();
    TEST_ASSERT_EQUAL_INT64(3000, loaded.generated_ms);
}

static void test_operation_order_and_repeated_events(void) {
    save();
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 1, NK_DATA_FEEDBACK_CLOSED, 2200));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 1, NK_DATA_FEEDBACK_APPLIED, 2200));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 1, NK_DATA_FEEDBACK_SHOWN, 1999));
    mark(NK_DATA_FEEDBACK_SHOWN, 2200);
    mark(NK_DATA_FEEDBACK_SHOWN, 2100);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 1, NK_DATA_FEEDBACK_CLOSED, 2199));
    mark(NK_DATA_FEEDBACK_CLOSED, 2300);
    mark(NK_DATA_FEEDBACK_CLOSED, 2250);
    mark(NK_DATA_FEEDBACK_APPLIED, 2400);
    load();
    TEST_ASSERT_EQUAL_INT64(2200, state.shown.value);
    TEST_ASSERT_EQUAL_INT64(2300, state.closed.value);
    TEST_ASSERT_EQUAL_INT64(2400, state.applied.value);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 2, NK_DATA_FEEDBACK_SHOWN, 2500));
}

static void test_history_aggregates_and_deletion_removes_it(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_history(data, history));
    for (size_t i = 0; i < NK_DATA_FEEDBACK_RULES; ++i) {
        TEST_ASSERT_FALSE(history[i].shown.has_value);
    }
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 2200);
    mark(NK_DATA_FEEDBACK_CLOSED, 2300);
    record.session_id = 2;
    record.generated_ms = 4000;
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 4100);
    mark(NK_DATA_FEEDBACK_APPLIED, 4200);
    record.rule = 13;
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 4300);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_history(data, history));
    TEST_ASSERT_EQUAL_INT64(4100, history[0].shown.value);
    TEST_ASSERT_EQUAL_INT64(2300, history[0].closed.value);
    TEST_ASSERT_EQUAL_INT64(4200, history[0].applied.value);
    TEST_ASSERT_EQUAL_INT64(4300, history[12].shown.value);
    sql("DELETE FROM session WHERE id=2;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_history(data, history));
    TEST_ASSERT_EQUAL_INT64(2200, history[0].shown.value);
    TEST_ASSERT_FALSE(history[0].applied.has_value);
    TEST_ASSERT_FALSE(history[12].shown.has_value);
}

static void test_invalid_input_and_parent(void) {
    record.session_id = 3;
    record.generated_ms = 6000;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_data_feedback_save(data, &record));
    record.session_id = 99;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
    record.session_id = 1;
    record.generated_ms = 1999;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
    record.generated_ms = 2000;
    strcpy(record.night_date, "2026-02-29");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
    strcpy(record.night_date, "2024-02-29");
    save();
    record.is_fallback = 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
    record.rule = 9;
    save();
    record.rule = 11;
    record.is_fallback = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
    record.variant = 3;
    save();
    memset(record.algo_ver, 'x', sizeof(record.algo_ver));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, &record));
}

static void test_bad_json_does_not_replace_saved_data(void) {
    save();
    strcpy(record.message_json, "[]");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_feedback_save(data, &record));
    load();
    TEST_ASSERT_TRUE(strstr(loaded.message_json, "ねむのき") != NULL);
    strcpy(record.message_json, "{}");
    strcpy(record.values_json, "not-json");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_feedback_save(data, &record));
    strcpy(record.values_json, "{}");
    strcpy(record.action_json, "true");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_feedback_save(data, &record));
}

static void test_missing_record_preserves_other_outputs(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT(0, found);
    TEST_ASSERT_EQUAL_INT64(999, loaded.session_id);
    TEST_ASSERT_EQUAL_INT64(999, state.shown.value);
}

static void test_corrupt_stored_data_preserves_outputs(void) {
    save();
    sql("PRAGMA ignore_check_constraints=ON; UPDATE feedback SET variant=4294967296;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT64(999, loaded.session_id);
    TEST_ASSERT_EQUAL_INT64(999, state.shown.value);
    TEST_ASSERT_EQUAL_INT(123, found);
    sql("UPDATE feedback SET variant=0,message_json='broken';");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    sql("UPDATE feedback SET message_json='{}',algo_ver=printf('%040d',1);");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    sql("UPDATE feedback SET algo_ver='test',shown_ms=-1;");
    history[0].shown = (nk_data_feedback_time){1, 777};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_feedback_history(data, history));
    TEST_ASSERT_EQUAL_INT64(777, history[0].shown.value);
}

static void test_caller_controls_transaction(void) {
    sql("BEGIN;");
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 2100);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_history(data, history));
    TEST_ASSERT_TRUE(history[0].shown.has_value);
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    strcpy(record.values_json, "[]");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_feedback_save(data, &record));
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    sql("ROLLBACK;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT(0, found);
}

static void test_encrypted_disk_round_trip(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed();
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 2100);
    mark(NK_DATA_FEEDBACK_APPLIED, 2200);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    load();
    TEST_ASSERT_EQUAL_STRING(record.message_json, loaded.message_json);
    TEST_ASSERT_EQUAL_INT64(2200, state.applied.value);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_history(data, history));
    TEST_ASSERT_EQUAL_INT64(2100, history[0].shown.value);
}

static void test_database_errors_preserve_outputs(void) {
    sql("DROP TABLE feedback;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_feedback_save(data, &record));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE,
                          nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT64(999, loaded.session_id);
    TEST_ASSERT_EQUAL_INT(123, found);
    history[0].shown = (nk_data_feedback_time){1, 777};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_feedback_history(data, history));
    TEST_ASSERT_EQUAL_INT64(777, history[0].shown.value);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE,
                          nk_data_feedback_mark(data, 1, 1, NK_DATA_FEEDBACK_SHOWN, 2100));
}

static void test_json_capacity_and_integer_boundaries(void) {
    memset(record.message_json, ' ', sizeof(record.message_json));
    record.message_json[0] = '{';
    record.message_json[sizeof(record.message_json) - 2] = '}';
    record.message_json[sizeof(record.message_json) - 1] = '\0';
    save();
    load();
    TEST_ASSERT_EQUAL_STRING(record.message_json, loaded.message_json);
    sql("UPDATE feedback SET action_json='{\"x\":\"'||printf('%01024d',0)||'\"}';");
    found = 123;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_feedback_get(data, 1, 1, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT(123, found);
    sql("DELETE FROM feedback; UPDATE session SET start_ms=0,end_ms=0 WHERE id=1;");
    record.generated_ms = 0;
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, 0);
    load();
    TEST_ASSERT_TRUE(state.shown.has_value);
    TEST_ASSERT_EQUAL_INT64(0, state.shown.value);
    record.generated_ms = INT64_MAX;
    save();
    mark(NK_DATA_FEEDBACK_SHOWN, INT64_MAX);
    mark(NK_DATA_FEEDBACK_APPLIED, INT64_MAX);
    load();
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, loaded.generated_ms);
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, state.applied.value);
}

static void test_invalid_api_arguments(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(NULL, &record));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_save(data, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_feedback_history(data, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_get(data, 1, 1, NULL, &state, &found));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_get(data, 1, 1, &loaded, NULL, &found));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_get(data, 1, 1, &loaded, &state, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_get(data, 1, 14, &loaded, &state, &found));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 1, (nk_data_feedback_operation)99, 2100));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark(data, 1, 1, NK_DATA_FEEDBACK_SHOWN, -1));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_round_trip_and_absent_action);
    RUN_TEST(test_regeneration_preserves_history_and_rejects_stale);
    RUN_TEST(test_operation_order_and_repeated_events);
    RUN_TEST(test_history_aggregates_and_deletion_removes_it);
    RUN_TEST(test_invalid_input_and_parent);
    RUN_TEST(test_bad_json_does_not_replace_saved_data);
    RUN_TEST(test_missing_record_preserves_other_outputs);
    RUN_TEST(test_corrupt_stored_data_preserves_outputs);
    RUN_TEST(test_caller_controls_transaction);
    RUN_TEST(test_encrypted_disk_round_trip);
    RUN_TEST(test_database_errors_preserve_outputs);
    RUN_TEST(test_json_capacity_and_integer_boundaries);
    RUN_TEST(test_invalid_api_arguments);
    return UNITY_END();
}
