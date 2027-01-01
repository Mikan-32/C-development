#include "data_alarm_settings.h"
#include "data_internal.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define TEST_DB  "nk_alarm_settings_test.db"
#define TEST_KEY "alarm-settings-unit-test-key"

static nk_data *s_data;

void setUp(void);
void tearDown(void);

/* テスト専用DBと、その補助ファイルを削除する。 */
static void remove_files(void) {
    const char *paths[] = {TEST_DB, TEST_DB "-wal", TEST_DB "-shm"};
    for (unsigned int i = 0; i < 3; ++i) {
        if (remove(paths[i]) != 0 && errno != ENOENT)
            TEST_FAIL_MESSAGE("Could not remove alarm settings test DB");
    }
}

/* 各テストに、暗号化した新しいDBを用意する。 */
void setUp(void) {
    s_data = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&s_data, TEST_DB, TEST_KEY, strlen(TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(s_data));
}

/* テストが失敗した場合も、DBを閉じて専用ファイルを削除する。 */
void tearDown(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(s_data));
    s_data = NULL;
    remove_files();
}

/* 故障や不正な保存状態を作るためのSQLを実行する。 */
static void sql(const char *text) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(s_data->database, text, NULL, NULL, NULL),
                                  sqlite3_errmsg(s_data->database));
}

/* 設定の全項目を比較する。構造体の詰め物には依存しない。 */
static void assert_settings(const nk_alarm_settings *expected, const nk_alarm_settings *actual) {
    TEST_ASSERT_EQUAL_INT(expected->weekday.enabled, actual->weekday.enabled);
    TEST_ASSERT_EQUAL_INT(expected->weekday.hour, actual->weekday.hour);
    TEST_ASSERT_EQUAL_INT(expected->weekday.minute, actual->weekday.minute);
    TEST_ASSERT_EQUAL_INT(expected->weekend.enabled, actual->weekend.enabled);
    TEST_ASSERT_EQUAL_INT(expected->weekend.hour, actual->weekend.hour);
    TEST_ASSERT_EQUAL_INT(expected->weekend.minute, actual->weekend.minute);
    TEST_ASSERT_EQUAL_INT(expected->snooze_min, actual->snooze_min);
    TEST_ASSERT_EQUAL_INT(expected->max_count, actual->max_count);
}

/* 初回起動では初期値を返し、勝手に設定行を書き込まないことを確認する。 */
static void test_missing_row_returns_defaults(void) {
    nk_alarm_settings loaded = {0};
    nk_alarm_settings expected = nk_alarm_settings_default();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&expected, &loaded);
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(s_data->database,
                                                        "SELECT COUNT(*) FROM alarm_settings;", -1,
                                                        &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(statement, 0));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
}

/* DBを閉じて開き直しても、全項目が復元され、更新で行が増えないことを確認する。 */
static void test_reopen_and_replace(void) {
    nk_alarm_settings saved = {
        .weekday = {true, 23, 59}, .weekend = {true, 0, 0}, .snooze_min = 15, .max_count = 5};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(s_data));
    s_data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_data_open_existing(&s_data, TEST_DB, TEST_KEY, strlen(TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(s_data));
    nk_alarm_settings loaded;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&saved, &loaded);
    saved.weekday.enabled = false;
    saved.snooze_min = 5;
    saved.max_count = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&saved, &loaded);
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(s_data->database,
                                                        "SELECT COUNT(*) FROM alarm_settings;", -1,
                                                        &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(1, sqlite3_column_int(statement, 0));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
}

/* 不正な引数では、保存済みの値も出力先も書き換えない。 */
static void test_invalid_arguments_keep_values(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    nk_alarm_settings invalid = saved;
    invalid.weekday.minute = 60;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_alarm_settings_save(s_data, &invalid));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_alarm_settings_save(s_data, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_alarm_settings_save(NULL, &saved));
    nk_alarm_settings loaded = saved;
    loaded.weekday.hour = 11;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_alarm_settings_load(NULL, &loaded));
    TEST_ASSERT_EQUAL_INT(11, loaded.weekday.hour);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_alarm_settings_load(s_data, NULL));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&saved, &loaded);
}

/* 書き込み失敗時は、前の設定と自動コミット状態を維持する。 */
static void test_write_failure_preserves_saved_values(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    nk_alarm_settings changed = saved;
    changed.weekday.hour = 12;
    sql("PRAGMA query_only=ON;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_alarm_settings_save(s_data, &changed));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(s_data->database));
    TEST_ASSERT_NOT_EQUAL(0, strlen(nk_data_last_error(s_data)));
    nk_alarm_settings loaded;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&saved, &loaded);
    sql("PRAGMA query_only=OFF;");
}

/* 呼び出し元のトランザクションを、勝手に確定・取り消ししない。 */
static void test_callers_transaction_is_preserved(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    sql("BEGIN; INSERT INTO consent(version,measurement,microphone,consented_ms) "
        "VALUES('alarm-test',1,0,1);");
    nk_alarm_settings changed = saved;
    changed.max_count = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_data_alarm_settings_save(s_data, &changed));
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(s_data->database));
    sql("ROLLBACK;");
    nk_alarm_settings loaded;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&saved, &loaded);
}

/* DBを直接操作した場合も、範囲外・小数・複数組の設定を拒否する。 */
static void test_database_constraints(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    const char *invalid[] = {"UPDATE alarm_settings SET weekday_hour=24;",
                             "UPDATE alarm_settings SET weekend_minute=-1;",
                             "UPDATE alarm_settings SET weekday_enabled=2;",
                             "UPDATE alarm_settings SET snooze_min=6;",
                             "UPDATE alarm_settings SET max_count=6;",
                             "UPDATE alarm_settings SET weekday_hour=6.5;",
                             "UPDATE alarm_settings SET id=2;"};
    for (unsigned int i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        TEST_ASSERT_NOT_EQUAL(SQLITE_OK,
                              sqlite3_exec(s_data->database, invalid[i], NULL, NULL, NULL));
    }
    nk_alarm_settings loaded;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    assert_settings(&saved, &loaded);
}

/* 不正な型・範囲・巨大な整数を読み込んでも、出力を変更しない。 */
static void test_corrupt_values_are_rejected(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    const char *invalid[] = {"UPDATE alarm_settings SET weekday_enabled=2;",
                             "UPDATE alarm_settings SET weekday_hour='bad';",
                             "UPDATE alarm_settings SET weekday_hour=4294967302;",
                             "UPDATE alarm_settings SET snooze_min=6;"};
    for (unsigned int i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        sql("PRAGMA ignore_check_constraints=ON;");
        sql(invalid[i]);
        nk_alarm_settings loaded = saved;
        loaded.weekday.hour = 11;
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_data_alarm_settings_load(s_data, &loaded));
        TEST_ASSERT_EQUAL_INT(11, loaded.weekday.hour);
        sql("PRAGMA ignore_check_constraints=OFF;");
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    }
}

/* 設定テーブルの読み取りに失敗した場合も、初期値で上書きしない。 */
static void test_missing_table_is_an_error(void) {
    sql("DROP TABLE alarm_settings;");
    nk_alarm_settings loaded = nk_alarm_settings_default();
    loaded.weekday.hour = 11;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_alarm_settings_load(s_data, &loaded));
    TEST_ASSERT_EQUAL_INT(11, loaded.weekday.hour);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_data_alarm_settings_save(s_data, &loaded));
}

/* 暗号化DBで、保存・復元・失敗時の保持を確認する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_missing_row_returns_defaults);
    RUN_TEST(test_reopen_and_replace);
    RUN_TEST(test_invalid_arguments_keep_values);
    RUN_TEST(test_write_failure_preserves_saved_values);
    RUN_TEST(test_callers_transaction_is_preserved);
    RUN_TEST(test_database_constraints);
    RUN_TEST(test_corrupt_values_are_rejected);
    RUN_TEST(test_missing_table_is_an_error);
    return UNITY_END();
}
