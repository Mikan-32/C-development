#include "android_analysis.h"
#include "android_bridge.h"
#include "data_internal.h"
#include "unity.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB      "nk_android_analysis_test.db"
#define NK_TEST_MISSING "nk_android_analysis_missing.db"
/* テスト専用。実機の鍵・計測データは使わない。 */
#define NK_TEST_KEY    "0123456789abcdef0123456789abcdef"
#define NK_TEST_END_MS INT64_C(183600000)

static nk_data *data;
static nk_android_analysis *worker;
static nk_app_job_request request;
static unsigned char key[NK_ANDROID_DB_KEY_SIZE];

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
    worker = NULL;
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
    request = (nk_app_job_request){
        .analysis = {.computed_ms = NK_TEST_END_MS + 2},
        .feedback = {.generated_ms = NK_TEST_END_MS + 3, .target_sleep_min = 420}};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_create(NK_TEST_DB, 1, &worker));
}

void tearDown(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_destroy(&worker));
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
    remove_files();
}

static nk_app_job_status wait_finished(nk_result expected) {
    nk_app_job_status status;
    bool finished = false;
    Uint64 started = SDL_GetTicks();
    do {
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_poll(worker, &status, &finished));
        TEST_ASSERT_TRUE(SDL_GetTicks() - started < 60000);
        if (!finished) {
            SDL_Delay(1);
        }
    } while (!finished);
    TEST_ASSERT_EQUAL_INT(expected, nk_android_analysis_wait(worker));
    TEST_ASSERT_EQUAL_INT(expected, status.result);
    return status;
}

static void test_copies_inputs_and_returns_owned_results(void) {
    nk_app_feedback_source source = {.session_id = 1};
    char name[] = "test sound";
    nk_app_sound_label sound = {.sound_id = 7, .name = name};
    nk_app_feedback_options observations = {
        .sources = &source, .source_count = 1, .sounds = &sound, .sound_count = 1};
    request.feedback.observations = &observations;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ALREADY_RUNNING,
                          nk_android_analysis_start(worker, key, sizeof(key), &request));
    /* 戻った直後に呼び出し元の全入力を変更しても、実行中のコピーには影響しない。 */
    memset(key, 0, sizeof(key));
    source.session_id = -1;
    name[0] = '\0';
    sound.name = NULL;
    observations.source_count = SIZE_MAX;
    request = (nk_app_job_request){0};
    nk_app_job_status status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_results(worker, &analysis, &feedback));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_TRUE(analysis->score.score.has_value);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, feedback->selection.home.rule);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_start(worker, key, sizeof(key), &request));
}

static void test_wrong_key_then_retry(void) {
    unsigned char wrong[NK_ANDROID_DB_KEY_SIZE] = {0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, wrong, sizeof(wrong), &request));
    nk_app_job_status status = wait_finished(NK_ERROR_DATABASE);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FAILED, status.state);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_OPEN, status.phase);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_SUCCEEDED, status.state);
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
}

static void test_worker_failure_rolls_back_and_can_retry(void) {
    sql("CREATE TRIGGER reject_feedback BEFORE INSERT ON feedback "
        "BEGIN SELECT RAISE(ABORT,'injected worker failure'); END;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    nk_app_job_status status = wait_finished(NK_ERROR_DATABASE);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_FEEDBACK, status.phase);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback WHERE session_id=1;"));
    sql("DROP TRIGGER reject_feedback;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_UINT64(2, status.attempt);
}

static void test_invalid_start_does_not_consume_attempt(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_start(worker, key, sizeof(key) - 1, &request));
    nk_app_feedback_options bad = {.source_count = 1};
    request.feedback.observations = &bad;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_start(worker, key, sizeof(key), &request));
    nk_app_sound_label sound = {.sound_id = 1, .name = ""};
    bad = (nk_app_feedback_options){.sounds = &sound, .sound_count = 1};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_start(worker, key, sizeof(key), &request));
    nk_app_job_status status;
    bool finished = false;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_poll(worker, &status, &finished));
    TEST_ASSERT_TRUE(finished);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_IDLE, status.state);
    TEST_ASSERT_EQUAL_UINT64(0, status.attempt);
    request.feedback.observations = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    status = wait_finished(NK_OK);
    TEST_ASSERT_EQUAL_UINT64(1, status.attempt);
}

static void test_missing_database_is_not_created(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_destroy(&worker));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_create(NK_TEST_MISSING, 1, &worker));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    nk_app_job_status status = wait_finished(NK_ERROR_DATABASE);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_OPEN, status.phase);
    FILE *file = fopen(NK_TEST_MISSING, "rb");
    int exists = file != NULL;
    if (file != NULL) {
        TEST_ASSERT_EQUAL_INT(0, fclose(file));
    }
    TEST_ASSERT_FALSE(exists);
}

static void test_destroy_waits_for_database_writes(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_start(worker, key, sizeof(key), &request));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_destroy(&worker));
    TEST_ASSERT_NULL(worker);
    TEST_ASSERT_EQUAL_INT64(1, scalar("SELECT COUNT(*) FROM night_result WHERE session_id=1;"));
    TEST_ASSERT_TRUE(scalar("SELECT COUNT(*) FROM feedback WHERE session_id=1;") > 0);
}

static void test_initial_state_and_unavailable_results(void) {
    nk_app_job_status status;
    bool finished = false;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_poll(worker, &status, &finished));
    TEST_ASSERT_TRUE(finished);
    TEST_ASSERT_EQUAL_INT(NK_APP_JOB_IDLE, status.state);
    TEST_ASSERT_EQUAL_INT64(1, status.session_id);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING, nk_android_analysis_wait(worker));
    const nk_app_night_analysis sentinel = {0};
    const nk_app_night_analysis *analysis = &sentinel;
    const nk_app_generated_feedback *feedback = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_analysis_results(worker, &analysis, &feedback));
    TEST_ASSERT_EQUAL_PTR(&sentinel, analysis);
    TEST_ASSERT_NULL(feedback);
    nk_android_analysis *empty = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_analysis_destroy(&empty));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_analysis_create(NK_TEST_DB, 1, &worker));
}

int main(void) {
    if (!SDL_Init(0)) {
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_copies_inputs_and_returns_owned_results);
    RUN_TEST(test_wrong_key_then_retry);
    RUN_TEST(test_worker_failure_rolls_back_and_can_retry);
    RUN_TEST(test_invalid_start_does_not_consume_attempt);
    RUN_TEST(test_missing_database_is_not_created);
    RUN_TEST(test_destroy_waits_for_database_writes);
    RUN_TEST(test_initial_state_and_unavailable_results);
    int result = UNITY_END();
    SDL_Quit();
    return result;
}
