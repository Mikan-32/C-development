#include "android_analysis_flow.h"
#include "android_bridge.h"
#include "data_internal.h"
#include "unity.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB "nk_analysis_flow_test.db"
/* テスト専用の固定キー。実機の鍵・計測データは使わない。 */
#define NK_TEST_KEY    "0123456789abcdef0123456789abcdef"
#define NK_TEST_END_MS INT64_C(183600000)

static nk_data *data;
static nk_android_analysis_flow *flow;
static unsigned char key[NK_ANDROID_DB_KEY_SIZE];
static int provider_calls;
static nk_result provider_result;
static SDL_ThreadID owner;

void setUp(void);
void tearDown(void);

static nk_result provide_key(void *userdata, unsigned char *output, size_t size) {
    TEST_ASSERT_EQUAL_PTR(&provider_calls, userdata);
    TEST_ASSERT_EQUAL_UINT64(owner, SDL_GetCurrentThreadID());
    TEST_ASSERT_EQUAL_UINT(sizeof(key), size);
    ++provider_calls;
    memcpy(output, key, size);
    return provider_result;
}

static void remove_file(const char *path) {
    errno = 0;
    TEST_ASSERT_TRUE(remove(path) == 0 || errno == ENOENT);
}

static void remove_files(void) {
    remove_file(NK_TEST_DB);
    remove_file(NK_TEST_DB "-wal");
    remove_file(NK_TEST_DB "-shm");
}

static void sql(const char *text) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, text, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static int64_t scalar(const char *text) {
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_prepare_v2(data->database, text, -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    int64_t value = sqlite3_column_int64(statement, 0);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
    return value;
}

void setUp(void) {
    data = NULL;
    flow = NULL;
    provider_calls = 0;
    provider_result = NK_OK;
    owner = SDL_GetCurrentThreadID();
    remove_files();
    memcpy(key, NK_TEST_KEY, sizeof(key));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, key, sizeof(key)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "placement,night_date,end_reason,app_ver,algo_ver) VALUES"
        "(3,0,10800000,0,420,0,0,'OK','1970-01-01','USER_STOP','test','capture-test'),"
        "(2,86400000,97200000,0,420,0,0,'OK','1970-01-02','USER_STOP','test','capture-test'),"
        "(1,172800000,183600000,0,420,0,0,'OK','1970-01-03','USER_STOP','test','capture-test');"
        "WITH RECURSIVE indices(idx) AS (VALUES(0) UNION ALL SELECT idx+1 FROM indices WHERE "
        "idx<359) INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,posture,flags) "
        "SELECT session.id,indices.idx,1,0,0,0,0 FROM session CROSS JOIN indices;");
    nk_app_night_analysis previous;
    nk_app_analysis_options options = {.computed_ms = NK_TEST_END_MS + 1};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 3, &options, &previous));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 2, &options, &previous));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_create(NK_TEST_DB, 420, provide_key,
                                                                 &provider_calls, &flow));
}

void tearDown(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_destroy(&flow));
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
    remove_files();
}

static nk_app_job_status wait_finished(nk_result expected) {
    Uint64 started = SDL_GetTicks();
    do {
        nk_result result = nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 3, 0);
        if (result != NK_OK) {
            TEST_ASSERT_EQUAL_INT(expected, result);
        }
        TEST_ASSERT_TRUE(SDL_GetTicks() - started < 60000);
        if (nk_android_analysis_flow_busy(flow)) {
            SDL_Delay(1);
        }
    } while (nk_android_analysis_flow_busy(flow));
    nk_app_job_status status;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_status(flow, &status));
    TEST_ASSERT_EQUAL_INT(expected, status.result);
    return status;
}

static int SDLCALL notify_from_sensor(void *userdata) {
    nk_android_analysis_flow_notify_saved(0, userdata);
    nk_android_analysis_flow_notify_saved(1, userdata);
    return 0;
}

static void test_thread_notification_starts_analysis_once(void) {
    SDL_Thread *sensor = SDL_CreateThread(notify_from_sensor, "test-saved", flow);
    TEST_ASSERT_NOT_NULL(sensor);
    SDL_WaitThread(sensor, NULL);
    TEST_ASSERT_TRUE(nk_android_analysis_flow_busy(flow));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 3, 0));
    memset(key, 0, sizeof(key));
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_INT64(1, status.session_id);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    TEST_ASSERT_EQUAL_INT(1, provider_calls);
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    nk_android_analysis_flow_notify_saved(1, flow);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 4, 0));
    TEST_ASSERT_FALSE(nk_android_analysis_flow_busy(flow));
    TEST_ASSERT_EQUAL_INT(1, provider_calls);
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_results(flow, &analysis, &feedback));
    TEST_ASSERT_TRUE(analysis->score.score.has_value);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, feedback->selection.home.rule);
}

static void test_key_provider_failure_needs_explicit_retry(void) {
    provider_result = NK_ERROR_IO;
    nk_android_analysis_flow_notify_saved(1, flow);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO,
                          nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 3, 0));
    nk_app_job_status status = wait_finished(NK_ERROR_IO);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_UINT64(0, status.attempt);
    TEST_ASSERT_EQUAL_INT(1, provider_calls);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    nk_android_analysis_flow_notify_saved(1, flow);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 4, 0));
    TEST_ASSERT_EQUAL_INT(1, provider_calls);
    provider_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 0));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_INT(2, provider_calls);
}

static void test_wrong_key_retry_fetches_fresh_key(void) {
    memset(key, 0, sizeof(key));
    nk_android_analysis_flow_notify_saved(1, flow);
    nk_app_job_status status = wait_finished(NK_ERROR_DATABASE);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    memcpy(key, NK_TEST_KEY, sizeof(key));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 0));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
    TEST_ASSERT_EQUAL_INT(2, provider_calls);
}

static void test_database_failure_rolls_back_before_retry(void) {
    sql("CREATE TRIGGER reject_feedback BEFORE INSERT ON feedback "
        "BEGIN SELECT RAISE(ABORT,'injected flow failure'); END;");
    nk_android_analysis_flow_notify_saved(1, flow);
    nk_app_job_status status = wait_finished(NK_ERROR_DATABASE);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FEEDBACK, status.phase);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback WHERE session_id=1;"));
    sql("DROP TRIGGER reject_feedback;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 0));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
}

static void test_busy_blocks_reset_and_preserves_next_notification(void) {
    nk_android_analysis_flow_notify_saved(1, flow);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_android_analysis_flow_reset(flow));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING,
                          nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 3, 0));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 3, 0));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_android_analysis_flow_reset(flow));
    nk_android_analysis_flow_notify_saved(2, flow);
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT64(2, status.session_id);
    TEST_ASSERT_EQUAL_INT(2, provider_calls);
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reset(flow));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_status(flow, &status));
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_IDLE, status.state);
    TEST_ASSERT_FALSE(nk_android_analysis_flow_busy(flow));
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_flow_results(flow, &analysis, &feedback));
    TEST_ASSERT_NULL(analysis);
    TEST_ASSERT_NULL(feedback);
}

static void test_bad_clock_fails_without_fetching_key(void) {
    nk_android_analysis_flow_notify_saved(-1, flow);
    TEST_ASSERT_FALSE(nk_android_analysis_flow_busy(flow));
    nk_android_analysis_flow_notify_saved(1, flow);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_analysis_flow_update(flow, -1, 0));
    TEST_ASSERT_EQUAL_INT(0, provider_calls);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 841));
    TEST_ASSERT_EQUAL_INT(0, provider_calls);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 540));
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
}

static void test_quality_failed_is_saved_without_retry_state(void) {
    sql("DELETE FROM epoch WHERE session_id=1 AND idx>=58;"
        "UPDATE session SET end_ms=start_ms+1740000 WHERE id=1;");
    nk_android_analysis_flow_notify_saved(1, flow);
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_results(flow, &analysis, &feedback));
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_FAILED, analysis->stages.quality.quality);
    TEST_ASSERT_FALSE(analysis->score.score.has_value);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 0));
}

static void test_destroy_waits_for_active_analysis(void) {
    nk_android_analysis_flow_notify_saved(1, flow);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 3, 0));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_destroy(&flow));
    TEST_ASSERT_NULL(flow);
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
}

static void test_startup_reanalysis_is_async_and_returns_latest(void) {
    sql("UPDATE night_result SET algo_ver='old-test';");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reanalyze(flow));
    TEST_ASSERT_TRUE(nk_android_analysis_flow_busy(flow));
    TEST_ASSERT_EQUAL_INT(0, provider_calls);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_android_analysis_flow_reanalyze(flow));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 3, 0));
    memset(key, 0, sizeof(key));
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_TRUE(status.reanalysis);
    TEST_ASSERT_EQUAL_UINT(3, status.total);
    TEST_ASSERT_EQUAL_UINT(3, status.completed);
    TEST_ASSERT_EQUAL_INT(1, provider_calls);
    TEST_ASSERT_EQUAL_INT64(
        3, scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='" NK_APP_ALGO_VER "';"));
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_results(flow, &analysis, &feedback));
    TEST_ASSERT_EQUAL_INT64(1, analysis->session_id);
}

static void test_reanalysis_failure_retries_whole_batch_and_keeps_atomicity(void) {
    sql("UPDATE night_result SET algo_ver='old-test';"
        "CREATE TRIGGER reject_second BEFORE INSERT ON feedback WHEN NEW.session_id=1 "
        "BEGIN SELECT RAISE(ABORT,'injected reanalysis failure'); END;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reanalyze(flow));
    nk_app_job_status status = wait_finished(NK_ERROR_DATABASE);
    TEST_ASSERT_TRUE(status.reanalysis);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_UINT(0, status.completed);
    TEST_ASSERT_EQUAL_INT64(2,
                            scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='old-test';"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback;"));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_update(flow, NK_TEST_END_MS + 4, 0));
    TEST_ASSERT_EQUAL_INT(1, provider_calls);
    sql("DROP TRIGGER reject_second;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 0));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
    TEST_ASSERT_EQUAL_UINT(3, status.completed);
    TEST_ASSERT_EQUAL_INT(2, provider_calls);
}

static void test_current_startup_has_no_results_and_next_recording_still_works(void) {
    nk_app_night_analysis previous;
    nk_app_analysis_options options = {.computed_ms = NK_TEST_END_MS + 1};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 1, &options, &previous));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reanalyze(flow));
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_TRUE(status.reanalysis);
    TEST_ASSERT_EQUAL_UINT(0, status.total);
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_flow_results(flow, &analysis, &feedback));
    nk_android_analysis_flow_notify_saved(1, flow);
    status = wait_finished(NK_OK);
    TEST_ASSERT_FALSE(status.reanalysis);
    TEST_ASSERT_EQUAL_UINT(1, status.total);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_results(flow, &analysis, &feedback));
    TEST_ASSERT_EQUAL_INT64(1, analysis->session_id);
}

static void test_reanalysis_key_failure_can_retry_and_failed_reset_clears_mode(void) {
    provider_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reanalyze(flow));
    nk_app_job_status status = wait_finished(NK_ERROR_IO);
    TEST_ASSERT_TRUE(status.reanalysis);
    TEST_ASSERT_EQUAL_UINT64(0, status.attempt);
    provider_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_retry(flow, NK_TEST_END_MS + 4, 0));
    status = wait_finished(NK_OK);
    TEST_ASSERT_TRUE(status.reanalysis);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reanalyze(flow));
    provider_result = NK_ERROR_IO;
    status = wait_finished(NK_ERROR_IO);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_reset(flow));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_flow_status(flow, &status));
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_IDLE, status.state);
    TEST_ASSERT_FALSE(status.reanalysis);
    TEST_ASSERT_FALSE(nk_android_analysis_flow_busy(flow));
}

int main(void) {
    if (!SDL_Init(0)) {
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_thread_notification_starts_analysis_once);
    RUN_TEST(test_key_provider_failure_needs_explicit_retry);
    RUN_TEST(test_wrong_key_retry_fetches_fresh_key);
    RUN_TEST(test_database_failure_rolls_back_before_retry);
    RUN_TEST(test_busy_blocks_reset_and_preserves_next_notification);
    RUN_TEST(test_bad_clock_fails_without_fetching_key);
    RUN_TEST(test_quality_failed_is_saved_without_retry_state);
    RUN_TEST(test_destroy_waits_for_active_analysis);
    RUN_TEST(test_startup_reanalysis_is_async_and_returns_latest);
    RUN_TEST(test_reanalysis_failure_retries_whole_batch_and_keeps_atomicity);
    RUN_TEST(test_current_startup_has_no_results_and_next_recording_still_works);
    RUN_TEST(test_reanalysis_key_failure_can_retry_and_failed_reset_clears_mode);
    int result = UNITY_END();
    SDL_Quit();
    return result;
}
