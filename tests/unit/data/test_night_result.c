#include "data_internal.h"
#include "data_night_result.h"
#include "unity.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB       "nk_night_result_api_test.db"
#define NK_TEST_KEY      "night-result-unit-test-key"
#define NK_TEST_START_MS INT64_C(1000)
#define NK_TEST_END_MS   INT64_C(12001000)

static nk_data *data;
static nk_data_night_result record;
static nk_data_night_result loaded;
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

static void seed_parent(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "app_ver,algo_ver) VALUES(1,1000,12001000,0,420,0,0,'test','test');");
}

void setUp(void) {
    data = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed_parent();

    record = (nk_data_night_result){
        .session_id = 1,
        .algo_ver = "0.1.0",
        .computed_ms = NK_TEST_END_MS + 1,
        .quality = "OK",
        .confidence = "MED",
        .stage_confidence = "MED",
        .valid_min = 200.0,
        .tib_min = 200.0,
        .unknown_min = 0.0,
        .awakenings = {1, 0},
        .turns = {1, 4},
        .score = {1, 65},
        .has_sleep_interval = 1,
        .onset_ms = NK_TEST_START_MS + INT64_C(600000),
        .final_wake_ms = NK_TEST_END_MS - INT64_C(600000),
        .score_parts = "{\"duration\":0,\"latency\":15,\"continuity\":25,\"efficiency\":15}",
        .stage_count = 400,
        .mood = {1, 2}};

    const double metrics[] = {180.0, 10.0, 0.0, 0.9, 30.0, 150.0, 20.0, 0.0, 12.0};
    for (size_t i = 0; i < NK_NIGHT_METRIC_COUNT; ++i) {
        record.metrics[i] = (nk_optional_double){1, metrics[i]};
    }
    for (size_t i = 0; i < 400; ++i) {
        record.hypnogram[i] = i < 20 || i >= 380 ? 1 : i < 80 ? 3 : 2;
    }
    loaded = (nk_data_night_result){.session_id = 777};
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
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_data_night_result_save(data, &record),
                                  nk_data_last_error(data));
}

static void load(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT(1, found);
}

static void test_round_trip_metrics_json_and_stages(void) {
    save();
    load();
    TEST_ASSERT_EQUAL_STRING(record.algo_ver, loaded.algo_ver);
    TEST_ASSERT_EQUAL_STRING(record.quality, loaded.quality);
    TEST_ASSERT_EQUAL_STRING(record.confidence, loaded.confidence);
    TEST_ASSERT_EQUAL_INT64(record.computed_ms, loaded.computed_ms);
    TEST_ASSERT_EQUAL_INT64(record.onset_ms, loaded.onset_ms);
    TEST_ASSERT_EQUAL_INT64(record.final_wake_ms, loaded.final_wake_ms);
    TEST_ASSERT_EQUAL_STRING(record.score_parts, loaded.score_parts);
    TEST_ASSERT_EQUAL_INT(400, loaded.stage_count);
    TEST_ASSERT_EQUAL_MEMORY(record.hypnogram, loaded.hypnogram, record.stage_count);
    for (size_t i = 0; i < NK_NIGHT_METRIC_COUNT; ++i) {
        TEST_ASSERT_TRUE(loaded.metrics[i].has_value);
        TEST_ASSERT_TRUE(fabs(record.metrics[i].value - loaded.metrics[i].value) < 1.0e-8);
    }
}

static void test_not_found_preserves_record(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT(0, found);
    TEST_ASSERT_EQUAL_INT64(777, loaded.session_id);
}

static void test_nulls_are_distinct_from_zero(void) {
    record.score.value = 0;
    save();
    load();
    TEST_ASSERT_TRUE(loaded.score.has_value);
    TEST_ASSERT_EQUAL_INT(0, loaded.score.value);

    record = (nk_data_night_result){.session_id = 1,
                                    .algo_ver = "0.1.0",
                                    .computed_ms = NK_TEST_END_MS + 2,
                                    .quality = "FAILED",
                                    .valid_min = 20.0,
                                    .tib_min = 20.0,
                                    .unknown_min = 180.0};
    save();
    load();
    TEST_ASSERT_FALSE(loaded.score.has_value);
    TEST_ASSERT_FALSE(loaded.metrics[NK_NIGHT_TST].has_value);
    TEST_ASSERT_FALSE(loaded.has_sleep_interval);
    TEST_ASSERT_EQUAL_INT(0, loaded.stage_count);
    TEST_ASSERT_EQUAL_STRING("", loaded.confidence);
}

static void test_reanalysis_preserves_mood_and_updates_result(void) {
    save();
    strcpy(record.algo_ver, "0.2.0");
    record.computed_ms += 10;
    record.score.value = 70;
    record.mood.value = 3;
    save();
    load();
    TEST_ASSERT_EQUAL_STRING("0.2.0", loaded.algo_ver);
    TEST_ASSERT_EQUAL_INT(70, loaded.score.value);
    TEST_ASSERT_TRUE(loaded.mood.has_value);
    TEST_ASSERT_EQUAL_INT(2, loaded.mood.value);
}

static void test_unfinished_missing_and_early_timestamp_are_rejected(void) {
    sql("INSERT INTO "
        "session(id,start_ms,tz_min,target_sleep_min,mic_used,light_used,app_ver,algo_ver) "
        "VALUES(2,1000,0,420,0,0,'test','test');");
    record.session_id = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_data_night_result_save(data, &record));
    record.session_id = 999;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &record));
    record.session_id = 1;
    record.computed_ms = NK_TEST_END_MS - 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &record));
}

static void test_invalid_record_is_rejected(void) {
    nk_data_night_result bad = record;
    bad.metrics[NK_NIGHT_TST].value = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &bad));
    bad = record;
    bad.stage_count = NK_NIGHT_STAGE_CAPACITY + 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &bad));
    bad = record;
    bad.hypnogram[0] = 4;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &bad));
    bad = record;
    bad.score.value = 101;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &bad));
    bad = record;
    memset(bad.algo_ver, 'x', sizeof(bad.algo_ver));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &bad));
    bad = record;
    bad.reasons = 128;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &bad));
}

static void test_json_failure_does_not_replace_existing_result(void) {
    save();
    record.score.value = 70;
    strcpy(record.score_parts, "not-json");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_night_result_save(data, &record));
    load();
    TEST_ASSERT_EQUAL_INT(65, loaded.score.value);
}

static void test_corrupt_or_oversized_stored_values_preserve_outputs(void) {
    save();
    sql("PRAGMA ignore_check_constraints=ON; UPDATE night_result SET quality='BROKEN';");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_night_result_get(data, 1, &loaded, &found));
    sql("UPDATE night_result SET quality='OK',algo_ver=printf('%040d',1);");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_night_result_get(data, 1, &loaded, &found));
    sql("UPDATE night_result SET algo_ver='0.1.0',score=1.5;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_night_result_get(data, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT64(777, loaded.session_id);
    TEST_ASSERT_EQUAL_INT(123, found);
}

static void test_caller_controls_transaction(void) {
    sql("BEGIN;");
    save();
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    strcpy(record.score_parts, "not-json");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_night_result_save(data, &record));
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    load();
    sql("ROLLBACK;");
    found = 123;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT(0, found);
}

static void test_older_analysis_cannot_replace_newer_result(void) {
    record.computed_ms += 10;
    save();
    record.computed_ms -= 5;
    record.score.value = 70;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_save(data, &record));
    load();
    TEST_ASSERT_EQUAL_INT(65, loaded.score.value);
}

static void test_delete_cascades_and_database_errors_preserve_outputs(void) {
    save();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_delete_session(data, 1));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT(0, found);
    found = 123;
    sql("DROP TABLE night_result;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_night_result_get(data, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT64(777, loaded.session_id);
    TEST_ASSERT_EQUAL_INT(123, found);
}

static void test_encrypted_file_round_trip(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed_parent();
    save();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    load();
    TEST_ASSERT_EQUAL_STRING(record.score_parts, loaded.score_parts);
    TEST_ASSERT_EQUAL_MEMORY(record.hypnogram, loaded.hypnogram, record.stage_count);
}

static void test_invalid_get_arguments(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_get(NULL, 1, &loaded, &found));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_get(data, 0, &loaded, &found));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_get(data, 1, NULL, &found));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_night_result_get(data, 1, &loaded, NULL));
    TEST_ASSERT_EQUAL_INT(123, found);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_round_trip_metrics_json_and_stages);
    RUN_TEST(test_not_found_preserves_record);
    RUN_TEST(test_nulls_are_distinct_from_zero);
    RUN_TEST(test_reanalysis_preserves_mood_and_updates_result);
    RUN_TEST(test_unfinished_missing_and_early_timestamp_are_rejected);
    RUN_TEST(test_invalid_record_is_rejected);
    RUN_TEST(test_json_failure_does_not_replace_existing_result);
    RUN_TEST(test_corrupt_or_oversized_stored_values_preserve_outputs);
    RUN_TEST(test_caller_controls_transaction);
    RUN_TEST(test_older_analysis_cannot_replace_newer_result);
    RUN_TEST(test_delete_cascades_and_database_errors_preserve_outputs);
    RUN_TEST(test_encrypted_file_round_trip);
    RUN_TEST(test_invalid_get_arguments);
    return UNITY_END();
}
