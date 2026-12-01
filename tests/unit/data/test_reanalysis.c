#include "data_internal.h"
#include "data_reanalysis.h"
#include "unity.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DAY     INT64_C(86400000)
#define NK_TEST_NOW     (INT64_C(200) * NK_TEST_DAY)
#define NK_TEST_VERSION "test-v2"
#define NK_TEST_KEY     "reanalysis-plan-unit-test-key"
#define NK_TEST_DB      "nk_reanalysis_snapshot_test.db"
#define NK_TEST_REASONS ((1U << 2) | (1U << 3))

static nk_data *data;
static nk_data *writer;
static nk_data_reanalysis_plan *plan;

void setUp(void);
void tearDown(void);

static void sql(const char *command) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK,
                                  sqlite3_exec(data->database, command, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static void remove_files(void) {
    /* この名前は本テストが作る合成DBだけに使う。 */
    const char *names[] = {NK_TEST_DB, NK_TEST_DB "-wal", NK_TEST_DB "-shm"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        FILE *file = fopen(names[i], "rb");
        if (file != NULL) {
            TEST_ASSERT_EQUAL_INT(0, fclose(file));
            TEST_ASSERT_EQUAL_INT(0, remove(names[i]));
        }
    }
}

void setUp(void) {
    data = NULL;
    writer = NULL;
    plan = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
}

void tearDown(void) {
    nk_data_reanalysis_plan_free(plan);
    plan = NULL;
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

static void add_session(int64_t id, int64_t end_ms, int finished) {
    const char *command =
        "INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "placement,end_reason,app_ver,algo_ver) VALUES(?1,?2,?3,0,420,0,0,'OK','USER_STOP',"
        "'test','capture-version');";
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_prepare_v2(data->database, command, -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_bind_int64(statement, 1, id));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_bind_int64(statement, 2, end_ms));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, finished ? sqlite3_bind_int64(statement, 3, end_ms)
                                              : sqlite3_bind_null(statement, 3));
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
}

static void add_result(int64_t id, int64_t end_ms, const char *version) {
    nk_data_night_result result = {
        .session_id = id, .computed_ms = end_ms, .reasons = NK_TEST_REASONS};
    TEST_ASSERT_TRUE(strlen(version) < sizeof(result.algo_ver));
    strcpy(result.algo_ver, version);
    strcpy(result.quality, "FAILED");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_save(data, &result));
}

static void load(int64_t now_ms) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        NK_OK, nk_data_reanalysis_plan_load(data, now_ms, NK_TEST_VERSION, &plan),
        nk_data_last_error(data));
}

static void test_inclusive_window_excludes_future_and_unfinished(void) {
    int64_t cutoff = NK_TEST_NOW - 90 * NK_TEST_DAY;
    add_session(1, cutoff - 1, 1);
    add_session(2, cutoff, 1);
    add_session(3, NK_TEST_NOW, 1);
    add_session(4, NK_TEST_NOW + 1, 1);
    add_session(5, NK_TEST_NOW, 0);
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_INT64(cutoff, plan->from_ms);
    TEST_ASSERT_EQUAL_INT64(NK_TEST_NOW, plan->now_ms);
    TEST_ASSERT_EQUAL_STRING(NK_TEST_VERSION, plan->algo_ver);
    TEST_ASSERT_EQUAL_UINT(2, plan->count);
    TEST_ASSERT_EQUAL_INT64(2, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_INT64(3, plan->items[1].session_id);
}

static void test_missing_result_refreshes_later_same_version_results(void) {
    for (int id = 1; id <= 4; ++id) {
        add_session(id, NK_TEST_NOW - (4 - id) * NK_TEST_DAY, 1);
    }
    add_result(1, NK_TEST_NOW - 3 * NK_TEST_DAY, NK_TEST_VERSION);
    add_result(3, NK_TEST_NOW - NK_TEST_DAY, NK_TEST_VERSION);
    add_result(4, NK_TEST_NOW, "test-v1");
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(3, plan->count);
    TEST_ASSERT_EQUAL_INT64(2, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_INT(NK_DATA_REANALYSIS_MISSING, plan->items[0].cause);
    TEST_ASSERT_FALSE(plan->items[0].has_previous);
    TEST_ASSERT_EQUAL_INT64(3, plan->items[1].session_id);
    TEST_ASSERT_EQUAL_INT(NK_DATA_REANALYSIS_HISTORY, plan->items[1].cause);
    TEST_ASSERT_TRUE(plan->items[1].has_previous);
    TEST_ASSERT_EQUAL_UINT(NK_TEST_REASONS, plan->items[1].previous_reasons);
    TEST_ASSERT_EQUAL_INT64(NK_TEST_NOW - NK_TEST_DAY, plan->items[1].previous_computed_ms);
    TEST_ASSERT_EQUAL_INT(NK_DATA_REANALYSIS_VERSION, plan->items[2].cause);
}

static void test_acquisition_version_does_not_determine_reanalysis(void) {
    add_session(1, NK_TEST_NOW - 1, 1);
    add_session(2, NK_TEST_NOW, 1);
    add_result(1, NK_TEST_NOW - 1, NK_TEST_VERSION);
    add_result(2, NK_TEST_NOW, "test-v1");
    sql("UPDATE session SET algo_ver='test-v2' WHERE id=2;");
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(1, plan->count);
    TEST_ASSERT_EQUAL_INT64(2, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_INT(NK_DATA_REANALYSIS_VERSION, plan->items[0].cause);
}

static void test_same_version_failed_result_is_not_retried_forever(void) {
    add_session(1, NK_TEST_NOW, 1);
    add_result(1, NK_TEST_NOW, NK_TEST_VERSION);
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(0, plan->count);
    TEST_ASSERT_NULL(plan->items);
}

static void test_old_version_outside_window_does_not_dirty_recent_history(void) {
    add_session(1, NK_TEST_NOW - 91 * NK_TEST_DAY, 1);
    add_result(1, NK_TEST_NOW - 91 * NK_TEST_DAY, "test-v1");
    add_session(2, NK_TEST_NOW, 1);
    add_result(2, NK_TEST_NOW, NK_TEST_VERSION);
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(0, plan->count);
}

static void test_equal_end_times_are_sorted_by_id(void) {
    add_session(9, NK_TEST_NOW, 1);
    add_session(3, NK_TEST_NOW, 1);
    add_session(6, NK_TEST_NOW, 1);
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(3, plan->count);
    TEST_ASSERT_EQUAL_INT64(3, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_INT64(6, plan->items[1].session_id);
    TEST_ASSERT_EQUAL_INT64(9, plan->items[2].session_id);
}

static void test_more_than_ninety_sessions_are_not_truncated(void) {
    for (int id = 1; id <= 200; ++id) {
        add_session(id, NK_TEST_NOW - 1000 + id, 1);
    }
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(200, plan->count);
    TEST_ASSERT_EQUAL_INT64(1, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_INT64(200, plan->items[199].session_id);
}

static void test_epoch_zero_and_large_now_do_not_overflow(void) {
    add_session(1, 0, 1);
    add_session(2, NK_TEST_DAY, 1);
    load(NK_TEST_DAY);
    TEST_ASSERT_EQUAL_INT64(0, plan->from_ms);
    TEST_ASSERT_EQUAL_UINT(2, plan->count);
    nk_data_reanalysis_plan_free(plan);
    plan = NULL;
    sql("DELETE FROM session;");
    int64_t cutoff = INT64_MAX - 90 * NK_TEST_DAY;
    add_session(3, cutoff - 1, 1);
    add_session(4, cutoff, 1);
    add_session(5, INT64_MAX, 1);
    load(INT64_MAX);
    TEST_ASSERT_EQUAL_INT64(cutoff, plan->from_ms);
    TEST_ASSERT_EQUAL_UINT(2, plan->count);
    TEST_ASSERT_EQUAL_INT64(INT64_MAX, plan->items[1].end_ms);
}

static void test_read_only_plan_preserves_caller_transaction_and_owns_output(void) {
    add_session(1, NK_TEST_NOW, 1);
    add_result(1, NK_TEST_NOW, "test-v1");
    sql("UPDATE night_result SET mood=2; PRAGMA query_only=ON; BEGIN;");
    int changes = sqlite3_total_changes(data->database);
    char version[] = NK_TEST_VERSION;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_reanalysis_plan_load(data, NK_TEST_NOW, version, &plan));
    version[0] = 'X';
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    TEST_ASSERT_EQUAL_INT(changes, sqlite3_total_changes(data->database));
    sql("ROLLBACK;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_STRING(NK_TEST_VERSION, plan->algo_ver);
    TEST_ASSERT_EQUAL_UINT(1, plan->count);
    TEST_ASSERT_EQUAL_INT64(1, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_UINT(NK_TEST_REASONS, plan->items[0].previous_reasons);
}

static void test_invalid_metadata_discards_partial_output(void) {
    add_session(1, NK_TEST_NOW - 1, 1);
    add_session(2, NK_TEST_NOW, 1);
    add_result(2, NK_TEST_NOW, "test-v1");
    sql("UPDATE night_result SET reasons='bad';");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_reanalysis_plan_load(data, NK_TEST_NOW, NK_TEST_VERSION, &plan));
    TEST_ASSERT_NULL(plan);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
    sql("UPDATE night_result SET reasons=0,algo_ver='12345678901234567890123456789012';");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_reanalysis_plan_load(data, NK_TEST_NOW, NK_TEST_VERSION, &plan));
    TEST_ASSERT_NULL(plan);
    sql("UPDATE night_result SET algo_ver='test-v1',computed_ms=computed_ms-1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_reanalysis_plan_load(data, NK_TEST_NOW, NK_TEST_VERSION, &plan));
    TEST_ASSERT_NULL(plan);
}

static void test_empty_database_and_invalid_arguments(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_reanalysis_plan_load(data, -1, NK_TEST_VERSION, &plan));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_reanalysis_plan_load(data, 0, "", &plan));
    TEST_ASSERT_NULL(plan);
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(0, plan->count);
    nk_data_reanalysis_plan *original = plan;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_reanalysis_plan_load(data, NK_TEST_NOW, NK_TEST_VERSION, &plan));
    TEST_ASSERT_EQUAL_PTR(original, plan);
    nk_data_reanalysis_plan_free(plan);
    plan = NULL;
    sql("DROP TABLE night_result;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE,
                          nk_data_reanalysis_plan_load(data, NK_TEST_NOW, NK_TEST_VERSION, &plan));
    TEST_ASSERT_NULL(plan);
}

typedef struct nk_snapshot_writer {
    int called;
    int result;
} nk_snapshot_writer;

static void change_version_during_read(sqlite3_context *context, int argc, sqlite3_value **argv) {
    nk_snapshot_writer *state = sqlite3_user_data(context);
    if (argc != 1) {
        sqlite3_result_error(context, "Unexpected argument count", -1);
        return;
    }
    if (state->called++ == 0) {
        state->result =
            sqlite3_exec(writer->database,
                         "UPDATE stored_night_result SET algo_ver='test-v2' WHERE session_id=2;",
                         NULL, NULL, NULL);
        if (state->result != SQLITE_OK) {
            sqlite3_result_error(context, "Concurrent test update failed", -1);
            return;
        }
    }
    sqlite3_result_value(context, argv[0]);
}

static void test_single_select_keeps_a_consistent_snapshot(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    for (int id = 1; id <= 3; ++id) {
        int64_t end = NK_TEST_NOW - 3 + id;
        add_session(id, end, 1);
        add_result(id, end, id == 2 ? "test-v1" : NK_TEST_VERSION);
    }
    nk_snapshot_writer state = {0};
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_create_function_v2(
                                         data->database, "reanalysis_pause", 1, SQLITE_UTF8, &state,
                                         change_version_during_read, NULL, NULL, NULL));
    sql("ALTER TABLE night_result RENAME TO stored_night_result;"
        "CREATE VIEW night_result AS SELECT session_id,reanalysis_pause(algo_ver) AS algo_ver,"
        "computed_ms,reasons FROM stored_night_result;");
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_open_existing(&writer, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    load(NK_TEST_NOW);
    TEST_ASSERT_TRUE(state.called > 0);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, state.result);
    TEST_ASSERT_EQUAL_UINT(2, plan->count);
    TEST_ASSERT_EQUAL_INT64(2, plan->items[0].session_id);
    TEST_ASSERT_EQUAL_INT(NK_DATA_REANALYSIS_VERSION, plan->items[0].cause);
    nk_data_reanalysis_plan_free(plan);
    plan = NULL;
    load(NK_TEST_NOW);
    TEST_ASSERT_EQUAL_UINT(0, plan->count);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_inclusive_window_excludes_future_and_unfinished);
    RUN_TEST(test_missing_result_refreshes_later_same_version_results);
    RUN_TEST(test_acquisition_version_does_not_determine_reanalysis);
    RUN_TEST(test_same_version_failed_result_is_not_retried_forever);
    RUN_TEST(test_old_version_outside_window_does_not_dirty_recent_history);
    RUN_TEST(test_equal_end_times_are_sorted_by_id);
    RUN_TEST(test_more_than_ninety_sessions_are_not_truncated);
    RUN_TEST(test_epoch_zero_and_large_now_do_not_overflow);
    RUN_TEST(test_read_only_plan_preserves_caller_transaction_and_owns_output);
    RUN_TEST(test_invalid_metadata_discards_partial_output);
    RUN_TEST(test_empty_database_and_invalid_arguments);
    RUN_TEST(test_single_select_keeps_a_consistent_snapshot);
    return UNITY_END();
}
