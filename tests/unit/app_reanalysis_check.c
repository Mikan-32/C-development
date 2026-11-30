#include "analysis_job.h"
#include "data_feedback.h"
#include "data_internal.h"
#include "data_night_result.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB      "nk_reanalysis_job_test.db"
#define NK_TEST_MISSING "nk_reanalysis_job_missing.db"
/* テスト専用の固定キー。実機のキーや計測データは使わない。 */
#define NK_TEST_KEY    "reanalysis-job-unit-test-key"
#define NK_TEST_END_MS INT64_C(183600000)

static nk_data *data;
static nk_app_analysis_job *job;
static nk_app_job_request request;
static nk_app_job_status status;
static int64_t visited[8];
static size_t visited_count;
static size_t highest_completed;

void setUp(void);
void tearDown(void);

static void remove_file(const char *path) {
    errno = 0;
    TEST_ASSERT_TRUE(remove(path) == 0 || errno == ENOENT);
}

static void remove_files(void) {
    remove_file(NK_TEST_DB);
    remove_file(NK_TEST_DB "-wal");
    remove_file(NK_TEST_DB "-shm");
    remove_file(NK_TEST_MISSING);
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
    job = NULL;
    visited_count = 0;
    highest_completed = 0;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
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
    request = (nk_app_job_request){
        .analysis = {.computed_ms = NK_TEST_END_MS + 2},
        .feedback = {.generated_ms = NK_TEST_END_MS + 3, .target_sleep_min = 420}};
    char path[] = NK_TEST_DB;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_create_reanalysis(path, &job));
    sql("UPDATE night_result SET algo_ver='old-test';");
    path[0] = 'X'; /* 呼び出し元のパス変更はジョブへ影響しない。 */
}

void tearDown(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_destroy(&job));
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
    remove_files();
}

static void progress(const nk_app_job_status *current, void *userdata) {
    TEST_ASSERT_EQUAL_PTR(&visited_count, userdata);
    TEST_ASSERT_TRUE(current->reanalysis);
    TEST_ASSERT_TRUE(current->completed <= current->total);
    if (current->completed > highest_completed) {
        highest_completed = current->completed;
    }
    if (current->state == NK_APP_JOB_RUNNING && current->phase == NK_APP_JOB_FEEDBACK) {
        TEST_ASSERT_TRUE(visited_count < sizeof(visited) / sizeof(visited[0]));
        visited[visited_count++] = current->session_id;
        /* 別接続からは途中の保存が見えない。最終COMMITまで旧結果のまま。 */
        TEST_ASSERT_EQUAL_INT64(2, scalar("SELECT COUNT(*) FROM night_result;"));
        TEST_ASSERT_EQUAL_INT64(
            2, scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='old-test';"));
    }
    TEST_ASSERT_EQUAL_INT(
        NK_ERROR_ALREADY_RUNNING,
        nk_app_analysis_job_run(job, NK_TEST_KEY, strlen(NK_TEST_KEY), &request, NULL, NULL));
    nk_app_analysis_job *original = job;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_app_analysis_job_destroy(&job));
    TEST_ASSERT_EQUAL_PTR(original, job);
}

static nk_result run(void) {
    return nk_app_analysis_job_run(job, NK_TEST_KEY, strlen(NK_TEST_KEY), &request, NULL, NULL);
}

static void read_status(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_status_get(job, &status));
}

static void recreate(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_destroy(&job));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_create_reanalysis(NK_TEST_DB, &job));
}

static void test_oldest_first_and_atomic_visibility(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_run(job, NK_TEST_KEY, strlen(NK_TEST_KEY),
                                                         &request, progress, &visited_count));
    TEST_ASSERT_EQUAL_UINT(3, visited_count);
    TEST_ASSERT_EQUAL_INT64(3, visited[0]);
    TEST_ASSERT_EQUAL_INT64(2, visited[1]);
    TEST_ASSERT_EQUAL_INT64(1, visited[2]);
    read_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_UINT(3, status.total);
    TEST_ASSERT_EQUAL_UINT(3, status.completed);
    TEST_ASSERT_EQUAL_UINT(3, highest_completed);
    TEST_ASSERT_EQUAL_INT64(
        3, scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='" NK_APP_ALGO_VER "';"));
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_results(job, &analysis, &feedback));
    TEST_ASSERT_EQUAL_INT64(1, analysis->session_id);
    TEST_ASSERT_TRUE(analysis->score.score.has_value);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, feedback->selection.home.rule);
}

static void test_late_failure_rolls_back_every_night_then_retries(void) {
    sql("CREATE TRIGGER reject_second BEFORE INSERT ON feedback WHEN NEW.session_id=1 "
        "BEGIN SELECT RAISE(ABORT,'injected third-night failure'); END;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE,
                          nk_app_analysis_job_run(job, NK_TEST_KEY, strlen(NK_TEST_KEY), &request,
                                                  progress, &visited_count));
    TEST_ASSERT_EQUAL_UINT(3, visited_count);
    TEST_ASSERT_TRUE(highest_completed >= 2);
    read_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FEEDBACK, status.phase);
    TEST_ASSERT_EQUAL_UINT(0, status.completed);
    TEST_ASSERT_EQUAL_INT64(2,
                            scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='old-test';"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback;"));
    sql("DROP TRIGGER reject_second;");
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
    TEST_ASSERT_EQUAL_UINT(3, status.completed);
}

static void test_process_restart_rebuilds_plan_after_failure(void) {
    sql("CREATE TRIGGER reject_last BEFORE INSERT ON feedback WHEN NEW.session_id=1 "
        "BEGIN SELECT RAISE(ABORT,'injected last-night failure'); END;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, run());
    recreate();
    sql("DROP TRIGGER reject_last;");
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    TEST_ASSERT_EQUAL_UINT(3, status.completed);
}

static void test_all_current_has_no_result_or_writes(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    int64_t feedback_count = scalar("SELECT COUNT(*) FROM feedback;");
    int64_t generated_sum = scalar("SELECT COALESCE(SUM(generated_ms),0) FROM feedback;");
    recreate();
    request.analysis.computed_ms += 100;
    request.feedback.generated_ms += 100;
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT(0, status.total);
    TEST_ASSERT_EQUAL_UINT(0, status.completed);
    TEST_ASSERT_EQUAL_INT64(feedback_count, scalar("SELECT COUNT(*) FROM feedback;"));
    TEST_ASSERT_EQUAL_INT64(generated_sum,
                            scalar("SELECT COALESCE(SUM(generated_ms),0) FROM feedback;"));
    const nk_app_night_analysis sentinel = {0};
    const nk_app_night_analysis *analysis = &sentinel;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_analysis_job_results(job, &analysis, &feedback));
    TEST_ASSERT_EQUAL_PTR(&sentinel, analysis);
    TEST_ASSERT_NULL(feedback);
}

static void test_q02_capture_fact_preserved_but_q11_retried(void) {
    nk_app_night_analysis output;
    nk_app_analysis_options options = {.computed_ms = NK_TEST_END_MS + 1, .acc_start_failed = 1};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 3, &options, &output));
    options.acc_start_failed = 0;
    options.analysis_error = 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 2, &options, &output));
    sql("UPDATE night_result SET algo_ver='old-test';");
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    TEST_ASSERT_TRUE(scalar("SELECT reasons FROM night_result WHERE session_id=3;") &
                     NK_ANALYSIS_Q02);
    TEST_ASSERT_FALSE(scalar("SELECT reasons FROM night_result WHERE session_id=2;") &
                      NK_ANALYSIS_Q11);
    read_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    recreate();
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT(0, status.total);
}

static void test_source_mood_consent_and_feedback_actions_preserved(void) {
    sql("INSERT INTO consent(version,measurement,microphone,consented_ms) VALUES('test',1,0,0);"
        "UPDATE night_result SET mood=2 WHERE session_id=3;");
    nk_data_feedback row = {.session_id = 3,
                            .night_date = "1970-01-01",
                            .rule = 9,
                            .algo_ver = "old-test",
                            .generated_ms = NK_TEST_END_MS + 1,
                            .values_json = "{}",
                            .message_json = "{\"body\":\"test\"}"};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_save(data, &row));
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_mark(data, 3, 9, NK_DATA_FEEDBACK_SHOWN, NK_TEST_END_MS + 1));
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_mark(data, 3, 9, NK_DATA_FEEDBACK_CLOSED, NK_TEST_END_MS + 1));
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_mark(data, 3, 9, NK_DATA_FEEDBACK_APPLIED, NK_TEST_END_MS + 1));
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    TEST_ASSERT_EQUAL_INT64(3,
                            scalar("SELECT COUNT(*) FROM session WHERE algo_ver='capture-test';"));
    TEST_ASSERT_EQUAL_INT64(1080, scalar("SELECT COUNT(*) FROM epoch;"));
    TEST_ASSERT_EQUAL_INT64(2, scalar("SELECT mood FROM night_result WHERE session_id=3;"));
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM consent;"));
    TEST_ASSERT_EQUAL_INT64(
        1, scalar("SELECT COUNT(*) FROM feedback WHERE session_id=3 AND rule_id='FB-09' "
                  "AND shown_ms=183600001 AND closed_ms=183600001 AND applied_ms=183600001;"));
}

static void test_future_computed_time_refuses_entire_batch(void) {
    sql("UPDATE night_result SET computed_ms=183600100 WHERE session_id=2;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, run());
    read_status();
    TEST_ASSERT_EQUAL_INT64(2, status.session_id);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_ANALYZE, status.phase);
    TEST_ASSERT_EQUAL_INT64(2,
                            scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='old-test';"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback;"));
}

static void test_window_excludes_old_unfinished_and_future(void) {
    sql("UPDATE session SET end_ms=NULL WHERE id=1;"
        "UPDATE session SET end_ms=183600100 WHERE id=2;");
    /* 1970-01-01のid=3は90日より前。id=2だけ未来に移動する。 */
    request.analysis.computed_ms = INT64_C(8000000000);
    request.feedback.generated_ms = request.analysis.computed_ms;
    sql("UPDATE session SET end_ms=8000000001 WHERE id=2;");
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT(0, status.total);
    TEST_ASSERT_EQUAL_INT64(2,
                            scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='old-test';"));
}

static void test_current_later_nights_refresh_after_missing_earlier(void) {
    nk_app_night_analysis output;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 1, &request.analysis, &output));
    sql("UPDATE night_result SET algo_ver='" NK_APP_ALGO_VER "';"
        "DELETE FROM night_result WHERE session_id=3;");
    ++request.analysis.computed_ms;
    ++request.feedback.generated_ms;
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT(3, status.total);
    TEST_ASSERT_EQUAL_INT64(
        3, scalar("SELECT COUNT(*) FROM night_result WHERE computed_ms=183600003;"));
}

static void test_invalid_batch_options_and_wrong_key(void) {
    request.analysis.analysis_error = 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, run());
    read_status();
    TEST_ASSERT_EQUAL_UINT64(0, status.attempt);
    request.analysis.analysis_error = 0;
    nk_app_feedback_options observations = {0};
    request.feedback.observations = &observations;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, run());
    request.feedback.observations = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE,
                          nk_app_analysis_job_run(job, "wrong-test-key", 14, &request, NULL, NULL));
    TEST_ASSERT_EQUAL_INT64(2,
                            scalar("SELECT COUNT(*) FROM night_result WHERE algo_ver='old-test';"));
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_oldest_first_and_atomic_visibility);
    RUN_TEST(test_late_failure_rolls_back_every_night_then_retries);
    RUN_TEST(test_process_restart_rebuilds_plan_after_failure);
    RUN_TEST(test_all_current_has_no_result_or_writes);
    RUN_TEST(test_q02_capture_fact_preserved_but_q11_retried);
    RUN_TEST(test_source_mood_consent_and_feedback_actions_preserved);
    RUN_TEST(test_future_computed_time_refuses_entire_batch);
    RUN_TEST(test_window_excludes_old_unfinished_and_future);
    RUN_TEST(test_current_later_nights_refresh_after_missing_earlier);
    RUN_TEST(test_invalid_batch_options_and_wrong_key);
    return UNITY_END();
}
