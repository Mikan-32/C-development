#include "analysis_job.h"
#include "data_internal.h"
#include "data_night_result.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB      "nk_analysis_job_test.db"
#define NK_TEST_MISSING "nk_analysis_job_missing.db"
/* テスト専用の固定キー。実機のキーや計測データは使わない。 */
#define NK_TEST_KEY    "analysis-job-unit-test-key"
#define NK_TEST_END_MS INT64_C(183600000)

static nk_data *data;
static nk_app_analysis_job *job;
static nk_app_job_request request;
static nk_app_job_status status;
static nk_app_job_phase phases[16];
static size_t phase_count;
static int callback_count;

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
    phase_count = 0;
    callback_count = 0;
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
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_create(path, 1, &job));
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

static void get_status(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_status_get(job, &status));
}

static void progress(const nk_app_job_status *current, void *userdata) {
    TEST_ASSERT_EQUAL_PTR(&callback_count, userdata);
    ++callback_count;
    get_status();
    TEST_ASSERT_EQUAL_INT(current->state, status.state);
    TEST_ASSERT_EQUAL_INT(current->phase, status.phase);
    TEST_ASSERT_EQUAL_INT64(1, current->session_id);
    /* 最終通知内も含め、再入や解放を拒否する。 */
    TEST_ASSERT_EQUAL_INT(
        NK_ERROR_ALREADY_RUNNING,
        nk_app_analysis_job_run(job, NK_TEST_KEY, strlen(NK_TEST_KEY), &request, NULL, NULL));
    nk_app_analysis_job *original = job;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING, nk_app_analysis_job_destroy(&job));
    TEST_ASSERT_EQUAL_PTR(original, job);
    if (current->state == NK_APP_JOB_RUNNING) {
        TEST_ASSERT_TRUE(phase_count < sizeof(phases) / sizeof(phases[0]));
        phases[phase_count++] = current->phase;
    }
}

static nk_result run(void) {
    return nk_app_analysis_job_run(job, NK_TEST_KEY, strlen(NK_TEST_KEY), &request, progress,
                                   &callback_count);
}

static void test_success_progress_and_owned_results(void) {
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_IDLE, status.state);
    TEST_ASSERT_EQUAL_UINT64(0, status.attempt);
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_NONE, status.phase);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    TEST_ASSERT_EQUAL_INT(6, callback_count);
    TEST_ASSERT_EQUAL_UINT(5, phase_count);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_OPEN, phases[0]);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_ANALYZE, phases[1]);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FEEDBACK, phases[2]);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_COMMIT, phases[3]);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_CLOSE, phases[4]);
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_TRUE(scalar("SELECT COUNT(*) FROM feedback WHERE session_id=1;") > 0);
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_results(job, &analysis, &feedback));
    TEST_ASSERT_NOT_NULL(analysis);
    TEST_ASSERT_NOT_NULL(feedback);
    /* 作成元の接続を閉じても、結果の所有権はジョブにある。 */
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_TRUE(analysis->score.score.has_value);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, feedback->selection.home.rule);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, run());
    get_status();
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
}

static void test_wrong_key_then_retry(void) {
    const char *wrong_key = "wrong-test-key";
    TEST_ASSERT_EQUAL_INT(
        NK_ERROR_DATABASE,
        nk_app_analysis_job_run(job, wrong_key, strlen(wrong_key), &request, NULL, NULL));
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_OPEN, status.phase);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, status.result);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
}

static void test_missing_database_is_not_created(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_destroy(&job));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_create(NK_TEST_MISSING, 1, &job));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, run());
    FILE *file = fopen(NK_TEST_MISSING, "rb");
    int exists = file != NULL;
    if (file != NULL) {
        TEST_ASSERT_EQUAL_INT(0, fclose(file));
    }
    TEST_ASSERT_FALSE(exists);
}

static void test_feedback_failure_rolls_back_analysis_and_can_retry(void) {
    sql("CREATE TRIGGER reject_feedback BEFORE INSERT ON feedback "
        "BEGIN SELECT RAISE(ABORT,'injected feedback failure'); END;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, run());
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FEEDBACK, status.phase);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_ROLLBACK, phases[phase_count - 1]);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback WHERE session_id=1;"));
    sql("DROP TRIGGER reject_feedback;");
    phase_count = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    get_status();
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
}

static void test_failure_preserves_existing_analysis(void) {
    nk_app_night_analysis previous;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 1, &request.analysis, &previous));
    int64_t before = scalar("SELECT computed_ms FROM night_result WHERE session_id=1;");
    ++request.analysis.computed_ms;
    ++request.feedback.generated_ms;
    sql("CREATE TRIGGER reject_feedback BEFORE INSERT ON feedback "
        "BEGIN SELECT RAISE(ABORT,'injected feedback failure'); END;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, run());
    TEST_ASSERT_EQUAL_INT64(before,
                            scalar("SELECT computed_ms FROM night_result WHERE session_id=1;"));
}

static void test_unfinished_session_is_not_analyzed(void) {
    sql("UPDATE session SET end_ms=NULL,end_reason=NULL WHERE id=1;");
    TEST_ASSERT_TRUE(run() != NK_OK);
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_ANALYZE, status.phase);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback WHERE session_id=1;"));
}

static void test_failed_measurement_quality_is_successful_processing(void) {
    sql("DELETE FROM epoch WHERE session_id=1 AND idx>=58;"
        "UPDATE session SET end_ms=start_ms+1740000 WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_OK, run());
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    nk_data_night_result stored;
    int found = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_TRUE(found);
    TEST_ASSERT_EQUAL_STRING("FAILED", stored.quality);
    TEST_ASSERT_FALSE(stored.score.has_value);
}

static void test_invalid_arguments_and_unavailable_results(void) {
    const nk_app_night_analysis sentinel = {0};
    const nk_app_night_analysis *analysis = &sentinel;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_analysis_job_results(job, &analysis, &feedback));
    TEST_ASSERT_EQUAL_PTR(&sentinel, analysis);
    TEST_ASSERT_NULL(feedback);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_analysis_job_run(job, NULL, 0, &request, NULL, NULL));
    request.feedback.generated_ms = request.analysis.computed_ms - 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, run());
    get_status();
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_IDLE, status.state);
    TEST_ASSERT_EQUAL_UINT64(0, status.attempt);
    nk_app_analysis_job *other = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analysis_job_create(":memory:", 1, &other));
    TEST_ASSERT_NULL(other);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_analysis_job_create(NK_TEST_DB, 1, &job));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analysis_job_destroy(&other));
}

static void test_transaction_guards_and_rollback(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_transaction_commit(data));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_rollback(data));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_begin(data));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_transaction_begin(data));
    sql("UPDATE session SET target_sleep_min=480 WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_rollback(data));
    TEST_ASSERT_EQUAL_INT64(420, scalar("SELECT target_sleep_min FROM session WHERE id=1;"));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_begin(data));
    sql("UPDATE session SET target_sleep_min=480 WHERE id=1;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_commit(data));
    TEST_ASSERT_EQUAL_INT64(480, scalar("SELECT target_sleep_min FROM session WHERE id=1;"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_success_progress_and_owned_results);
    RUN_TEST(test_wrong_key_then_retry);
    RUN_TEST(test_missing_database_is_not_created);
    RUN_TEST(test_feedback_failure_rolls_back_analysis_and_can_retry);
    RUN_TEST(test_failure_preserves_existing_analysis);
    RUN_TEST(test_unfinished_session_is_not_analyzed);
    RUN_TEST(test_failed_measurement_quality_is_successful_processing);
    RUN_TEST(test_invalid_arguments_and_unavailable_results);
    RUN_TEST(test_transaction_guards_and_rollback);
    return UNITY_END();
}
