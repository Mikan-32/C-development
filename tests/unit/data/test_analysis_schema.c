#include "data_internal.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_DB  "nk_analysis_schema_test.db"
#define NK_TEST_KEY "analysis-schema-unit-test-key"

static nk_data *data;

void setUp(void);
void tearDown(void);

static void remove_file(const char *path) {
    if (remove(path) != 0 && errno != ENOENT) {
        TEST_FAIL_MESSAGE("Could not remove test database");
    }
}

static void remove_files(void) {
    remove_file(NK_TEST_DB);
    remove_file(NK_TEST_DB "-wal");
    remove_file(NK_TEST_DB "-shm");
}

void setUp(void) {
    data = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
}

void tearDown(void) {
    if (data != NULL) {
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
    remove_files();
}

static void sql(const char *text) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, text, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static int scalar(const char *text) {
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_prepare_v2(data->database, text, -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    int value = sqlite3_column_int(statement, 0);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
    return value;
}

static void rejected(const char *text) {
    TEST_ASSERT_TRUE(sqlite3_exec(data->database, text, NULL, NULL, NULL) != SQLITE_OK);
}

static void seed_recording(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "app_ver,algo_ver) VALUES(1,1000,1801000,0,420,0,0,'test','test');"
        "INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,flags) VALUES(1,0,1,0,0);"
        "INSERT INTO event(session_id,t_ms,dur_ms,type) VALUES(1,1000,0,'USER');");
}

static void seed_results(void) {
    sql("INSERT INTO night_result(session_id,algo_ver,computed_ms,quality,reasons,"
        "valid_min,tib_min,unknown_min) VALUES(1,'test',1801001,'OK',0,30,30,0);"
        "INSERT INTO feedback(session_id,night_date,rule_id,algo_ver,generated_ms,message_json) "
        "VALUES(1,'2026-11-28','FB-01','test',1801001,'{}');");
}

static void test_fresh_schema_and_repeated_creation(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(3, scalar("PRAGMA user_version;"));
    TEST_ASSERT_EQUAL_INT(2, scalar("SELECT COUNT(*) FROM sqlite_master WHERE type='table' "
                                    "AND name IN ('night_result','feedback');"));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(3, scalar("PRAGMA user_version;"));
}

static void test_version_one_upgrade_preserves_recordings(void) {
    seed_recording();
    sql("DROP TABLE feedback; DROP TABLE night_result; PRAGMA user_version=1;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(3, scalar("PRAGMA user_version;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM session;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM epoch;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM event;"));
    seed_results();
}

/* 版2からの更新で、既存の計測と分析結果を保持して設定テーブルを作る。 */
static void test_version_two_upgrade_preserves_results(void) {
    seed_recording();
    seed_results();
    sql("DROP TABLE alarm_settings; PRAGMA user_version=2;");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(3, scalar("PRAGMA user_version;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM session;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM epoch;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM event;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM night_result;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM feedback;"));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT COUNT(*) FROM alarm_settings;"));
}

/* 設定テーブルの作成だけを拒否し、移行失敗時の原子性を確認できるようにする。 */
static int deny_alarm_table(void *context, int action, const char *name, const char *argument,
                            const char *database, const char *source) {
    (void)context;
    (void)argument;
    (void)database;
    (void)source;
    return action == SQLITE_CREATE_TABLE && name != NULL && strcmp(name, "alarm_settings") == 0
               ? SQLITE_DENY
               : SQLITE_OK;
}

/* 版3への更新が失敗したら、版2と既存の記録を保持する。 */
static void test_failed_version_three_upgrade_is_atomic(void) {
    seed_recording();
    seed_results();
    sql("DROP TABLE alarm_settings; PRAGMA user_version=2;");
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_set_authorizer(data->database, deny_alarm_table, NULL));
    nk_result result = nk_data_create_schema(data);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_set_authorizer(data->database, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, result);
    TEST_ASSERT_EQUAL_INT(2, scalar("PRAGMA user_version;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM session;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM night_result;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM feedback;"));
    TEST_ASSERT_EQUAL_INT(
        0, scalar("SELECT COUNT(*) FROM sqlite_master WHERE name='alarm_settings';"));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
}

static void test_future_version_is_not_downgraded(void) {
    sql("CREATE TABLE future_data(value INTEGER); INSERT INTO future_data VALUES(99);"
        "PRAGMA user_version=99;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(99, scalar("PRAGMA user_version;"));
    TEST_ASSERT_EQUAL_INT(99, scalar("SELECT value FROM future_data;"));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT COUNT(*) FROM sqlite_master WHERE name='session';"));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
}

static void test_callers_transaction_is_not_rolled_back(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("BEGIN; INSERT INTO consent(version,measurement,microphone,consented_ms) "
        "VALUES('test',1,0,1);");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_create_schema(data));
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM consent;"));
    sql("ROLLBACK;");
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT COUNT(*) FROM consent;"));
}

static void test_failed_upgrade_is_atomic(void) {
    seed_recording();
    sql("DROP TABLE feedback; DROP TABLE night_result;"
        "CREATE TABLE feedback(id INTEGER); PRAGMA user_version=1;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(1, scalar("PRAGMA user_version;"));
    TEST_ASSERT_EQUAL_INT(0,
                          scalar("SELECT COUNT(*) FROM sqlite_master WHERE name='night_result';"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM session;"));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
}

static void test_null_zero_and_visibility_constraints(void) {
    seed_recording();
    seed_results();
    TEST_ASSERT_EQUAL_INT(1,
                          scalar("SELECT score IS NULL AND snore_min IS NULL FROM night_result;"));
    sql("UPDATE night_result SET tst_min=0,score=0,score_parts='{\"duration\":0}';");
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT score IS NOT NULL AND score=0 FROM night_result;"));
    rejected("UPDATE night_result SET score=101;");
    rejected("UPDATE night_result SET reasons=128;");
    rejected("UPDATE night_result SET quality='FAILED';");
    rejected("UPDATE night_result SET se=1.1;");
    rejected("UPDATE night_result SET mood=4;");
    rejected("UPDATE night_result SET score_parts='not-json';");
    sql("UPDATE night_result SET quality='INSUFFICIENT',score_reference_only=1;");
    sql("UPDATE night_result SET "
        "quality='FAILED',score=NULL,score_parts=NULL,score_reference_only=0;");
    rejected("UPDATE night_result SET hypnogram=X'010203';");
}

static void test_record_deletion_removes_derived_data(void) {
    seed_recording();
    seed_results();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_delete_session(data, 1));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT COUNT(*) FROM night_result;"));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT COUNT(*) FROM feedback;"));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT COUNT(*) FROM session;"));
}

static void test_feedback_constraints_and_foreign_keys(void) {
    seed_recording();
    seed_results();
    rejected(
        "INSERT INTO feedback(session_id,night_date,rule_id,algo_ver,generated_ms,message_json) "
        "VALUES(1,'2026-11-28','FB-01','test',1,'{}');");
    rejected("UPDATE feedback SET rule_id='FB-11';");
    rejected("UPDATE feedback SET is_fallback=1;");
    rejected("UPDATE feedback SET message_json='not-json';");
    rejected("UPDATE night_result SET session_id=999;");
    sql("UPDATE feedback SET rule_id='FB-11',variant=1;");
    sql("UPDATE feedback SET rule_id='FB-09',variant=0,is_fallback=1;");
}

static void test_encrypted_file_reopens_without_losing_results(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    seed_recording();
    seed_results();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, NK_TEST_DB, NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM night_result;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT COUNT(*) FROM feedback;"));

    FILE *file = fopen(NK_TEST_DB, "rb");
    TEST_ASSERT_NOT_NULL(file);
    char header[16];
    size_t count = fread(header, 1, sizeof(header), file);
    int closed = fclose(file);
    TEST_ASSERT_EQUAL_INT(16, count);
    TEST_ASSERT_EQUAL_INT(0, closed);
    TEST_ASSERT_TRUE(memcmp(header, "SQLite format 3\0", sizeof(header)) != 0);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fresh_schema_and_repeated_creation);
    RUN_TEST(test_version_one_upgrade_preserves_recordings);
    RUN_TEST(test_version_two_upgrade_preserves_results);
    RUN_TEST(test_failed_version_three_upgrade_is_atomic);
    RUN_TEST(test_future_version_is_not_downgraded);
    RUN_TEST(test_callers_transaction_is_not_rolled_back);
    RUN_TEST(test_failed_upgrade_is_atomic);
    RUN_TEST(test_null_zero_and_visibility_constraints);
    RUN_TEST(test_record_deletion_removes_derived_data);
    RUN_TEST(test_feedback_constraints_and_foreign_keys);
    RUN_TEST(test_encrypted_file_reopens_without_losing_results);
    return UNITY_END();
}
