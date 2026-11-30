#include "data_internal.h"
#include "feedback_history.h"
#include "unity.h"

#include <limits.h>
#include <string.h>

#define NK_TEST_DAY INT64_C(86400000)
#define NK_TEST_KEY "feedback-history-unit-test-key"

static nk_data *data;
static nk_app_feedback_history history;

void setUp(void);
void tearDown(void);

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
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO "
        "session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,app_ver,algo_ver) "
        "VALUES(1,0,0,0,420,0,0,'test','test');"
        "INSERT INTO feedback(session_id,night_date,rule_id,algo_ver,generated_ms,message_json) "
        "VALUES(1,'1970-01-01','FB-03','0.1.0',0,'{}'),"
        "(1,'1970-01-01','FB-12','0.1.0',0,'{}');");
    history = (nk_app_feedback_history){.day_offset = 777};
}

void tearDown(void) {
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
}

static void load(int64_t now, int tz, const int *changed) {
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_app_load_feedback_history(data, now, tz, "1970-01-01", 10, changed, &history));
}

static int contains(int rule) {
    nk_feedback_rule_result rules = {.ok_nights7 = 3, .ok_nights14 = 10};
    rules.matched[rule] = 1;
    nk_feedback_selection selected;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_select(&rules, &history.selection, &selected));
    for (size_t i = 0; i < selected.list_count; ++i) {
        if ((int)selected.list[i].rule == rule) {
            return 1;
        }
    }
    return 0;
}

static void test_unknown_history_and_known_zero(void) {
    load(0, 0, NULL);
    TEST_ASSERT_FALSE(history.selection.history[3].shown_days_ago.has_value);
    sql("UPDATE feedback SET shown_ms=0 WHERE rule_id='FB-03';");
    load(0, 0, NULL);
    TEST_ASSERT_TRUE(history.selection.history[3].shown_days_ago.has_value);
    TEST_ASSERT_EQUAL_INT(0, history.selection.history[3].shown_days_ago.value);
    TEST_ASSERT_FALSE(contains(3));
}

static void test_three_seven_fourteen_day_boundaries(void) {
    sql("UPDATE feedback SET shown_ms=0 WHERE rule_id='FB-03';");
    load(3 * NK_TEST_DAY - 1, 0, NULL);
    TEST_ASSERT_FALSE(contains(3));
    load(3 * NK_TEST_DAY, 0, NULL);
    TEST_ASSERT_TRUE(contains(3));
    sql("UPDATE feedback SET closed_ms=0 WHERE rule_id='FB-03';");
    load(7 * NK_TEST_DAY - 1, 0, NULL);
    TEST_ASSERT_FALSE(contains(3));
    load(7 * NK_TEST_DAY, 0, NULL);
    TEST_ASSERT_TRUE(contains(3));
    sql("UPDATE feedback SET applied_ms=0 WHERE rule_id='FB-03';");
    load(14 * NK_TEST_DAY - 1, 0, NULL);
    TEST_ASSERT_FALSE(contains(3));
    load(14 * NK_TEST_DAY, 0, NULL);
    TEST_ASSERT_TRUE(contains(3));
}

static void test_fb12_thirty_days_and_evidence_exception(void) {
    sql("UPDATE feedback SET shown_ms=0;");
    int changed[NK_FB_RULE_COUNT + 1] = {0};
    changed[3] = 1;
    changed[12] = 1;
    load(NK_TEST_DAY, 0, changed);
    TEST_ASSERT_TRUE(contains(3));
    TEST_ASSERT_FALSE(contains(12));
    sql("UPDATE feedback SET closed_ms=0 WHERE rule_id='FB-03';");
    load(NK_TEST_DAY, 0, changed);
    TEST_ASSERT_FALSE(contains(3));
    load(30 * NK_TEST_DAY - 1, 0, changed);
    TEST_ASSERT_FALSE(contains(12));
    load(30 * NK_TEST_DAY, 0, changed);
    TEST_ASSERT_TRUE(contains(12));
}

static void test_timezone_calendar_boundaries(void) {
    sql("UPDATE feedback SET shown_ms=916740000 WHERE rule_id='FB-03';");
    load(INT64_C(918000000), 540, NULL);
    TEST_ASSERT_EQUAL_INT(1, history.selection.history[3].shown_days_ago.value);
    sql("UPDATE feedback SET shown_ms=781140000 WHERE rule_id='FB-03';");
    load(INT64_C(781200000), -60, NULL);
    TEST_ASSERT_EQUAL_INT(1, history.selection.history[3].shown_days_ago.value);
}

static void test_future_history_and_large_age(void) {
    sql("UPDATE feedback SET shown_ms=9223372036854775807 WHERE rule_id='FB-03';");
    load(0, 840, NULL);
    TEST_ASSERT_EQUAL_INT(0, history.selection.history[3].shown_days_ago.value);
    TEST_ASSERT_FALSE(contains(3));
    sql("UPDATE feedback SET shown_ms=0 WHERE rule_id='FB-03';");
    load(INT64_MAX, 840, NULL);
    TEST_ASSERT_EQUAL_INT(INT_MAX, history.selection.history[3].shown_days_ago.value);
}

static void test_anchor_date_offsets_and_leap_years(void) {
    int64_t now = scalar("SELECT CAST(strftime('%s','2024-03-01') AS INTEGER)*1000;");
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_app_load_feedback_history(data, now, 0, "2024-02-29", 10, NULL, &history));
    TEST_ASSERT_EQUAL_INT(1, history.day_offset);
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_app_load_feedback_history(data, 0, 0, "1970-01-02", 10, NULL, &history));
    TEST_ASSERT_EQUAL_INT(0, history.day_offset);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_load_feedback_history(
                                                 data, now, 0, "1900-02-29", 10, NULL, &history));
}

static void test_latest_operation_across_sessions(void) {
    sql("UPDATE feedback SET shown_ms=0 WHERE rule_id='FB-03';"
        "INSERT INTO "
        "session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,app_ver,algo_ver) "
        "VALUES(2,0,0,0,420,0,0,'test','test');"
        "INSERT INTO "
        "feedback(session_id,night_date,rule_id,algo_ver,generated_ms,message_json,shown_ms) "
        "VALUES(2,'1970-01-02','FB-03','0.1.0',0,'{}',86400000);");
    load(2 * NK_TEST_DAY, 0, NULL);
    TEST_ASSERT_EQUAL_INT(1, history.selection.history[3].shown_days_ago.value);
}

static void test_errors_preserve_output(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_load_feedback_history(data, -1, 0, "1970-01-01",
                                                                          10, NULL, &history));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_load_feedback_history(
                                                 data, 0, 841, "1970-01-01", 10, NULL, &history));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_load_feedback_history(data, 0, 0, "bad", 10, NULL, &history));
    int changed[NK_FB_RULE_COUNT + 1] = {0};
    changed[3] = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_load_feedback_history(data, 0, 0, "1970-01-01",
                                                                          10, changed, &history));
    sql("PRAGMA ignore_check_constraints=ON; UPDATE feedback SET closed_ms=-1 WHERE "
        "rule_id='FB-03';");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_load_feedback_history(data, 0, 0, "1970-01-01",
                                                                        10, NULL, &history));
    TEST_ASSERT_EQUAL_INT(777, history.day_offset);
    sql("DROP TABLE feedback;");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_app_load_feedback_history(data, 0, 0, "1970-01-01",
                                                                          10, NULL, &history));
    TEST_ASSERT_EQUAL_INT(777, history.day_offset);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_unknown_history_and_known_zero);
    RUN_TEST(test_three_seven_fourteen_day_boundaries);
    RUN_TEST(test_fb12_thirty_days_and_evidence_exception);
    RUN_TEST(test_timezone_calendar_boundaries);
    RUN_TEST(test_future_history_and_large_age);
    RUN_TEST(test_anchor_date_offsets_and_leap_years);
    RUN_TEST(test_latest_operation_across_sessions);
    RUN_TEST(test_errors_preserve_output);
    return UNITY_END();
}
