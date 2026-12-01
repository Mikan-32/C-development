#include "data_internal.h"
#include "data_night_result.h"
#include "night_analysis.h"
#include "unity.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_KEY    "night-analysis-unit-test-key"
#define NK_TEST_END_MS INT64_C(25200000)

static nk_data *data;
static nk_app_analysis_options options;
static nk_app_night_analysis result;
static nk_data_night_result stored;

void setUp(void);
void tearDown(void);

static void sql(const char *value) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, value, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

void setUp(void) {
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO "
        "session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,placement,"
        "night_date,end_reason,app_ver,algo_ver) "
        "VALUES(1,0,25200000,540,420,0,0,'OK','1970-01-01','USER_STOP','test','dev-accel-1');"
        "WITH RECURSIVE indices(idx) AS (VALUES(0) UNION ALL SELECT idx+1 FROM indices WHERE "
        "idx<839) "
        "INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,posture,flags) "
        "SELECT 1,idx,1.0,0.0,0,0,0 FROM indices;");
    options = (nk_app_analysis_options){.computed_ms = NK_TEST_END_MS + 1};
    result = (nk_app_night_analysis){.score = {.usable_weight = 777}};
    stored = (nk_data_night_result){0};
}

void tearDown(void) {
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
}

static void analyze(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_app_analyze_night(data, 1, &options, &result),
                                  nk_data_last_error(data));
    int found = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_EQUAL_INT(1, found);
}

static void test_complete_analysis_and_storage(void) {
    analyze();
    TEST_ASSERT_EQUAL_INT64(1, result.session_id);
    TEST_ASSERT_EQUAL_INT64(options.computed_ms, result.computed_ms);
    TEST_ASSERT_EQUAL_INT(540, result.tz_min);
    TEST_ASSERT_EQUAL_STRING("1970-01-01", result.night_date);
    TEST_ASSERT_EQUAL_STRING(NK_APP_ALGO_VER, stored.algo_ver);
    TEST_ASSERT_EQUAL_STRING("OK", stored.quality);
    TEST_ASSERT_EQUAL_STRING("HIGH", stored.confidence);
    TEST_ASSERT_EQUAL_UINT(NK_ANALYSIS_Q01, stored.reasons);
    TEST_ASSERT_EQUAL_INT64(NK_TEST_END_MS + 1, stored.computed_ms);
    TEST_ASSERT_EQUAL_INT(840, stored.stage_count);
    TEST_ASSERT_EQUAL_INT(100, stored.score.value);
    TEST_ASSERT_TRUE(stored.score.has_value);
    TEST_ASSERT_TRUE(fabs(stored.metrics[NK_NIGHT_TST].value - 420.0) < 1e-9);
    TEST_ASSERT_TRUE(fabs(stored.metrics[NK_NIGHT_SE].value - 1.0) < 1e-9);
    TEST_ASSERT_EQUAL_INT64(0, stored.onset_ms);
    TEST_ASSERT_EQUAL_INT64(NK_TEST_END_MS, stored.final_wake_ms);
    TEST_ASSERT_EQUAL_INT(85, result.score.usable_weight);
    TEST_ASSERT_TRUE(result.visibility.show_score);
    TEST_ASSERT_FALSE(result.visibility.show_snore);
    TEST_ASSERT_FALSE(stored.metrics[NK_NIGHT_SNORE].has_value);
    TEST_ASSERT_EQUAL_STRING(
        "{\"duration\":30.00,\"latency\":15.00,\"continuity\":25.00,\"efficiency\":15.00}",
        stored.score_parts);
    TEST_ASSERT_EQUAL_MEMORY(result.stages.stages, stored.hypnogram, stored.stage_count);
}

static void test_insufficient_reference_and_failed_short_session(void) {
    sql("DELETE FROM epoch WHERE idx>=240; UPDATE session SET end_ms=7200000 WHERE id=1;");
    analyze();
    TEST_ASSERT_EQUAL_STRING("INSUFFICIENT", stored.quality);
    TEST_ASSERT_TRUE(stored.reasons & NK_ANALYSIS_Q06);
    TEST_ASSERT_EQUAL_INT(1, stored.score_reference_only);
    TEST_ASSERT_EQUAL_STRING("LOW", stored.confidence);
    TEST_ASSERT_TRUE(result.visibility.score_reference_only);
    sql("DELETE FROM epoch WHERE idx>=58; UPDATE session SET end_ms=1740000 WHERE id=1;");
    ++options.computed_ms;
    analyze();
    TEST_ASSERT_EQUAL_STRING("FAILED", stored.quality);
    TEST_ASSERT_TRUE(stored.reasons & NK_ANALYSIS_Q03);
    TEST_ASSERT_EQUAL_INT(0, stored.stage_count);
    TEST_ASSERT_FALSE(stored.score.has_value);
    TEST_ASSERT_FALSE(stored.metrics[NK_NIGHT_TST].has_value);
    TEST_ASSERT_EQUAL_STRING("", stored.score_parts);
    TEST_ASSERT_FALSE(result.visibility.show_metrics);
}

static void test_offbed_suppresses_score(void) {
    sql("UPDATE epoch SET flags=4;");
    analyze();
    TEST_ASSERT_EQUAL_STRING("INSUFFICIENT", stored.quality);
    TEST_ASSERT_TRUE(stored.reasons & NK_ANALYSIS_Q07);
    TEST_ASSERT_FALSE(stored.score.has_value);
    TEST_ASSERT_FALSE(result.visibility.show_score);
    TEST_ASSERT_FALSE(result.visibility.show_stage_breakdown);
}

static void test_missing_epochs_are_kept_unknown(void) {
    sql("DELETE FROM epoch WHERE idx IN (200,201);");
    analyze();
    TEST_ASSERT_TRUE(stored.reasons & NK_ANALYSIS_Q04);
    TEST_ASSERT_EQUAL_INT(NK_STAGE_UNKNOWN, stored.hypnogram[200]);
    TEST_ASSERT_EQUAL_INT(NK_STAGE_UNKNOWN, stored.hypnogram[201]);
    TEST_ASSERT_TRUE(fabs(stored.unknown_min - 1.0) < 1e-9);
    TEST_ASSERT_TRUE(fabs(stored.valid_min - 419.0) < 1e-9);
}

static void test_audio_features_and_no_sleep(void) {
    sql("UPDATE session SET mic_used=1 WHERE id=1; "
        "UPDATE epoch SET mic_cov=1,snore_s=30,breath_bpm=12,breath_q=1;");
    analyze();
    TEST_ASSERT_TRUE(result.visibility.show_snore);
    TEST_ASSERT_TRUE(result.visibility.show_breath);
    TEST_ASSERT_TRUE(stored.metrics[NK_NIGHT_SNORE].has_value);
    TEST_ASSERT_TRUE(fabs(stored.metrics[NK_NIGHT_SNORE].value - 420.0) < 1e-9);
    TEST_ASSERT_TRUE(fabs(stored.metrics[NK_NIGHT_BREATH].value - 12.0) < 1e-9);
    sql("UPDATE epoch SET move_n=30;");
    ++options.computed_ms;
    analyze();
    TEST_ASSERT_FALSE(stored.has_sleep_interval);
    TEST_ASSERT_FALSE(stored.score.has_value);
    TEST_ASSERT_FALSE(result.visibility.show_stages);
    TEST_ASSERT_FALSE(stored.metrics[NK_NIGHT_SNORE].has_value);
}

static void test_history_uses_local_onset_and_rejects_unknown_placement(void) {
    sql("UPDATE session SET start_ms=1768003200000,end_ms=1768028400000,"
        "night_date='2026-01-10',tz_min=-60,placement='SKIP' WHERE id=1;"
        "WITH RECURSIVE nights(ago) AS (VALUES(1) UNION ALL SELECT ago+1 FROM nights WHERE ago<3) "
        "INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "night_date,end_reason,app_ver,algo_ver) "
        "SELECT 100+ago,1768003200000-ago*86400000,1768028400000-ago*86400000,"
        "-60,420,0,0,date('2026-01-10',printf('-%d day',ago)),'USER_STOP','test','test' FROM "
        "nights;"
        "INSERT INTO night_result(session_id,algo_ver,computed_ms,quality,valid_min,tib_min,"
        "unknown_min,onset_ms,final_wake_ms) SELECT "
        "id,'0.1.0',end_ms+1,'OK',420,420,0,start_ms,end_ms "
        "FROM session WHERE id>=101;");
    options.computed_ms = INT64_C(1768028400001);
    analyze();
    TEST_ASSERT_EQUAL_INT(100, result.score.usable_weight);
    TEST_ASSERT_TRUE(result.score.parts[NK_SCORE_PART_REGULARITY].has_value);
    TEST_ASSERT_TRUE(fabs(result.score.parts[NK_SCORE_PART_REGULARITY].value - 15.0) < 1e-9);
    TEST_ASSERT_EQUAL_STRING("MED", stored.confidence);
    TEST_ASSERT_NOT_NULL(strstr(stored.score_parts, "\"regularity\":15.00"));
    sql("UPDATE night_result SET algo_ver='old' WHERE session_id>=101;");
    ++options.computed_ms;
    analyze();
    TEST_ASSERT_EQUAL_INT(85, result.score.usable_weight);
    TEST_ASSERT_FALSE(result.score.parts[NK_SCORE_PART_REGULARITY].has_value);
}

static void test_reanalysis_keeps_mood_and_stale_output_unchanged(void) {
    analyze();
    sql("UPDATE night_result SET mood=2;");
    ++options.computed_ms;
    analyze();
    TEST_ASSERT_TRUE(stored.mood.has_value);
    TEST_ASSERT_EQUAL_INT(2, stored.mood.value);
    --options.computed_ms;
    result.score.usable_weight = 777;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(data, 1, &options, &result));
    TEST_ASSERT_EQUAL_INT(777, result.score.usable_weight);
    int found;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_EQUAL_INT64(options.computed_ms + 1, stored.computed_ms);
}

static void test_calculation_error_does_not_replace_previous_result(void) {
    analyze();
    sql("UPDATE epoch SET breath_bpm=0 WHERE idx=10;");
    ++options.computed_ms;
    result.score.usable_weight = 777;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_analyze_night(data, 1, &options, &result));
    TEST_ASSERT_EQUAL_INT(777, result.score.usable_weight);
    int found;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_EQUAL_INT64(options.computed_ms - 1, stored.computed_ms);
    TEST_ASSERT_EQUAL_INT(100, stored.score.value);
}

static void test_write_error_and_caller_transaction(void) {
    sql("BEGIN;");
    analyze();
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    sql("ROLLBACK;");
    int found = 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_EQUAL_INT(0, found);
    analyze();
    sql("CREATE TRIGGER reject_analysis BEFORE UPDATE ON night_result "
        "BEGIN SELECT RAISE(ABORT,'test write failure'); END;");
    ++options.computed_ms;
    result.score.usable_weight = 777;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_app_analyze_night(data, 1, &options, &result));
    TEST_ASSERT_EQUAL_INT(777, result.score.usable_weight);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_EQUAL_INT64(options.computed_ms - 1, stored.computed_ms);
}

static void test_explicit_failure_flags_and_error_reason(void) {
    sql("UPDATE session SET end_reason='ERROR' WHERE id=1;");
    analyze();
    TEST_ASSERT_EQUAL_STRING("OK", stored.quality);
    options.acc_start_failed = 1;
    ++options.computed_ms;
    analyze();
    TEST_ASSERT_EQUAL_STRING("FAILED", stored.quality);
    TEST_ASSERT_TRUE(stored.reasons & NK_ANALYSIS_Q02);
    options.acc_start_failed = 0;
    options.analysis_error = 1;
    ++options.computed_ms;
    analyze();
    TEST_ASSERT_TRUE(stored.reasons & NK_ANALYSIS_Q11);
    TEST_ASSERT_FALSE(stored.score.has_value);
}

static void test_invalid_input_and_unfinished_session(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(NULL, 1, &options, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(data, 1, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(data, 1, &options, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(data, 99, &options, &result));
    options.acc_start_failed = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(data, 1, &options, &result));
    options.acc_start_failed = 0;
    options.computed_ms = NK_TEST_END_MS - 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analyze_night(data, 1, &options, &result));
    options.computed_ms = NK_TEST_END_MS + 1;
    sql("UPDATE session SET target_sleep_min=0 WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_analyze_night(data, 1, &options, &result));
    sql("UPDATE session SET end_ms=NULL WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING,
                          nk_app_analyze_night(data, 1, &options, &result));
    TEST_ASSERT_EQUAL_INT(777, result.score.usable_weight);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_complete_analysis_and_storage);
    RUN_TEST(test_insufficient_reference_and_failed_short_session);
    RUN_TEST(test_offbed_suppresses_score);
    RUN_TEST(test_missing_epochs_are_kept_unknown);
    RUN_TEST(test_audio_features_and_no_sleep);
    RUN_TEST(test_history_uses_local_onset_and_rejects_unknown_placement);
    RUN_TEST(test_reanalysis_keeps_mood_and_stale_output_unchanged);
    RUN_TEST(test_calculation_error_does_not_replace_previous_result);
    RUN_TEST(test_write_error_and_caller_transaction);
    RUN_TEST(test_explicit_failure_flags_and_error_reason);
    RUN_TEST(test_invalid_input_and_unfinished_session);
    return UNITY_END();
}
