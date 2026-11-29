#include "data_feedback.h"
#include "data_internal.h"
#include "feedback_generate.h"
#include "night_analysis.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

#define NK_TEST_KEY "feedback-generate-unit-test-key"

static nk_data *data;
static nk_app_feedback_request request;
static nk_app_generated_feedback *output;
static nk_data_feedback stored;
static nk_data_feedback_state state;

void setUp(void);
void tearDown(void);

static void sql(const char *value) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, sqlite3_exec(data->database, value, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static int64_t scalar(const char *value) {
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_prepare_v2(data->database, value, -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    int64_t result = sqlite3_column_int64(statement, 0);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
    return result;
}

static void add_night(int id, const char *date) {
    char command[1024];
    /* 日付はテスト内の固定値だけを使う。製品APIはバインド変数を使う。 */
    int count = snprintf(
        command, sizeof(command),
        "INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,"
        "light_used,placement,night_date,end_reason,app_ver,algo_ver) VALUES"
        "(%d,CAST(strftime('%%s','%s') AS INTEGER)*1000,"
        "CAST(strftime('%%s','%s') AS INTEGER)*1000+10800000,540,420,0,0,"
        "'OK','%s','USER_STOP','test','capture-test');"
        "WITH RECURSIVE indices(idx) AS (VALUES(0) UNION ALL SELECT idx+1 FROM indices "
        "WHERE idx<359) INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,posture,flags) "
        "SELECT %d,idx,1,0,0,0,0 FROM indices;",
        id, date, date, date, id);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    sql(command);
}

static void analyze(int id, int acc_failed, int analysis_error) {
    char command[80];
    int count = snprintf(command, sizeof(command), "SELECT end_ms FROM session WHERE id=%d;", id);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(command));
    nk_app_analysis_options options = {.computed_ms = scalar(command) + 1,
                                       .acc_start_failed = acc_failed,
                                       .analysis_error = analysis_error};
    nk_app_night_analysis result;
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_app_analyze_night(data, id, &options, &result),
                                  nk_data_last_error(data));
}

void setUp(void) {
    data = NULL;
    output = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    add_night(3, "2026-11-26");
    add_night(2, "2026-11-27");
    add_night(1, "2026-11-28");
    analyze(3, 0, 0);
    analyze(2, 0, 0);
    analyze(1, 0, 0);
    request = (nk_app_feedback_request){.generated_ms =
                                            scalar("SELECT end_ms+1 FROM session WHERE id=1;"),
                                        .target_sleep_min = 420};
}

void tearDown(void) {
    nk_app_generated_feedback_free(output);
    output = NULL;
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
}

static void generate(void) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(NK_OK, nk_app_generate_feedback(data, 1, &request, &output),
                                  nk_data_last_error(data));
}

static void release_output(void) {
    nk_app_generated_feedback_free(output);
    output = NULL;
}

static void load(int rule) {
    int found = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_get(data, 1, rule, &stored, &state, &found));
    TEST_ASSERT_EQUAL_INT(1, found);
}

static void test_generate_select_and_save(void) {
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, output->selection.home.rule);
    TEST_ASSERT_EQUAL_STRING("FB-03", output->home.message.rule_id);
    TEST_ASSERT_EQUAL_INT(2, output->selection.list_count);
    TEST_ASSERT_EQUAL_INT64(
        2, scalar("SELECT COUNT(*) FROM feedback WHERE json_extract(values_json,'$.selected')=1;"));
    load(3);
    TEST_ASSERT_NOT_NULL(strstr(stored.values_json, "\"home\":true"));
    TEST_ASSERT_EQUAL_INT64(request.generated_ms, stored.generated_ms);
    TEST_ASSERT_NOT_NULL(strstr(stored.message_json, "\"evidence\":["));
    TEST_ASSERT_FALSE(state.shown.has_value);
    TEST_ASSERT_FALSE(state.closed.has_value);
    TEST_ASSERT_FALSE(state.applied.has_value);
}

static void test_empty_selection_keeps_operation_history(void) {
    generate();
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_mark(data, 1, 3, NK_DATA_FEEDBACK_SHOWN, request.generated_ms + 1));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_mark(data, 1, 3, NK_DATA_FEEDBACK_CLOSED,
                                                       request.generated_ms + 2));
    release_output();
    for (int i = 1; i <= NK_FB_RULE_COUNT; ++i) {
        char command[512];
        int size = snprintf(
            command, sizeof(command),
            "INSERT INTO feedback(session_id,night_date,rule_id,variant,algo_ver,generated_ms,"
            "message_json,shown_ms,closed_ms) SELECT id,night_date,'FB-%02d',%d,'0.1.0',"
            "end_ms+1,'{}',end_ms+2,end_ms+3 FROM session WHERE id=1 "
            "ON CONFLICT(session_id,rule_id) DO UPDATE SET closed_ms=excluded.closed_ms;",
            i, i == 11 ? 1 : 0);
        TEST_ASSERT_TRUE(size > 0 && (size_t)size < sizeof(command));
        sql(command);
    }
    request.generated_ms += 10;
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_NONE, output->selection.home.rule);
    TEST_ASSERT_EQUAL_INT(0, output->selection.list_count);
    TEST_ASSERT_EQUAL_INT64(
        0, scalar("SELECT COUNT(*) FROM feedback WHERE json_extract(values_json,'$.selected')=1;"));
    load(3);
    TEST_ASSERT_TRUE(state.shown.has_value);
    TEST_ASSERT_TRUE(state.closed.has_value);
    TEST_ASSERT_EQUAL_INT64(request.generated_ms - 8, state.closed.value);
}

static void test_failed_batch_restores_all_previous_rows(void) {
    generate();
    release_output();
    int64_t previous = request.generated_ms;
    sql("CREATE TRIGGER reject_feedback BEFORE UPDATE ON feedback "
        "WHEN NEW.rule_id='FB-11' AND json_extract(NEW.values_json,'$.selected')=1 "
        "BEGIN SELECT RAISE(ABORT,'test failure'); END;");
    ++request.generated_ms;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, nk_app_generate_feedback(data, 1, &request, &output));
    TEST_ASSERT_NULL(output);
    load(3);
    TEST_ASSERT_EQUAL_INT64(previous, stored.generated_ms);
    load(11);
    TEST_ASSERT_EQUAL_INT64(previous, stored.generated_ms);
    TEST_ASSERT_EQUAL_INT64(
        2, scalar("SELECT COUNT(*) FROM feedback WHERE json_extract(values_json,'$.selected')=1;"));
}

static void test_stale_generation_and_caller_transaction(void) {
    sql("BEGIN;");
    generate();
    TEST_ASSERT_FALSE(sqlite3_get_autocommit(data->database));
    release_output();
    sql("ROLLBACK;");
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback;"));
    generate();
    release_output();
    --request.generated_ms;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_generate_feedback(data, 1, &request, &output));
    TEST_ASSERT_NULL(output);
}

static void test_unavailable_versions_use_generic_fallback(void) {
    sql("UPDATE night_result SET algo_ver='old';");
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_09, output->selection.home.rule);
    TEST_ASSERT_TRUE(output->selection.home.is_fallback);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_NONE, output->home.action.type);
    TEST_ASSERT_EQUAL_INT(1, output->home.message.step_count);
    load(9);
    TEST_ASSERT_TRUE(stored.is_fallback);
    TEST_ASSERT_EQUAL_STRING("", stored.action_json);
}

static void test_fewer_than_three_nights(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_delete_session(data, 2));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_delete_session(data, 3));
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_NONE, output->selection.home.rule);
    TEST_ASSERT_EQUAL_INT(2, output->selection.nights_until_advice);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback;"));
}

static void test_escaped_sound_name_round_trips_as_json(void) {
    add_night(4, "2026-11-25");
    sql("UPDATE epoch SET move_n=30 WHERE session_id IN (3,4) AND idx<80;"
        "INSERT INTO event(session_id,t_ms,dur_ms,type,value) "
        "SELECT id,start_ms,0,'SOUND_START',7 FROM session WHERE id IN (1,2);");
    analyze(4, 0, 0);
    analyze(3, 0, 0);
    nk_app_feedback_source sources[4] = {{.session_id = 1, .sound_events_complete = 1},
                                         {.session_id = 2, .sound_events_complete = 1},
                                         {.session_id = 3, .sound_events_complete = 1},
                                         {.session_id = 4, .sound_events_complete = 1}};
    nk_app_sound_label label = {.sound_id = 7, .name = "雨\"\\\nの音"};
    nk_app_feedback_options observations = {
        .sources = sources, .source_count = 4, .sounds = &label, .sound_count = 1};
    request.observations = &observations;
    generate();
    load(5);
    TEST_ASSERT_NOT_NULL(strstr(stored.message_json, "\\\""));
    TEST_ASSERT_NOT_NULL(strstr(stored.message_json, "\\\\"));
    TEST_ASSERT_EQUAL_INT64(
        1, scalar("SELECT json_valid(message_json) FROM feedback WHERE rule_id='FB-05';"));
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            data->database,
            "SELECT json_extract(message_json,'$.body') FROM feedback WHERE rule_id='FB-05';", -1,
            &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    int matched = 0;
    for (size_t i = 0; i < output->selection.list_count; ++i) {
        if (output->selection.list[i].rule == NK_FB_RULE_05) {
            TEST_ASSERT_EQUAL_STRING(output->list[i].message.body,
                                     (const char *)sqlite3_column_text(statement, 0));
            matched = 1;
        }
    }
    TEST_ASSERT_TRUE(matched);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(statement));
}

static void test_missing_name_candidate_is_not_selected(void) {
    add_night(4, "2026-11-25");
    sql("UPDATE epoch SET move_n=30 WHERE session_id IN (3,4) AND idx<80;"
        "INSERT INTO event(session_id,t_ms,dur_ms,type,value) "
        "SELECT id,start_ms,0,'SOUND_START',7 FROM session WHERE id IN (1,2);");
    analyze(4, 0, 0);
    analyze(3, 0, 0);
    nk_app_feedback_source sources[4] = {{.session_id = 1, .sound_events_complete = 1},
                                         {.session_id = 2, .sound_events_complete = 1},
                                         {.session_id = 3, .sound_events_complete = 1},
                                         {.session_id = 4, .sound_events_complete = 1}};
    nk_app_feedback_options observations = {.sources = sources, .source_count = 4};
    request.observations = &observations;
    generate();
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback WHERE rule_id='FB-05';"));
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, output->selection.home.rule);
}

static void test_metadata_capacity_failure_rolls_back(void) {
    generate();
    release_output();
    load(3);
    memset(stored.values_json, 'a', sizeof(stored.values_json));
    memcpy(stored.values_json, "{\"x\":\"", 6);
    stored.values_json[sizeof(stored.values_json) - 3] = '"';
    stored.values_json[sizeof(stored.values_json) - 2] = '}';
    stored.values_json[sizeof(stored.values_json) - 1] = '\0';
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_save(data, &stored));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_data_feedback_replace(data, 1, request.generated_ms + 1, NULL, 0));
    load(3);
    TEST_ASSERT_EQUAL_INT64(request.generated_ms, stored.generated_ms);
    TEST_ASSERT_EQUAL_INT(NK_DATA_FEEDBACK_VALUES_CAPACITY - 1, strlen(stored.values_json));
    TEST_ASSERT_NULL(strstr(stored.values_json, "selected"));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(data->database));
}

static void test_invalid_requests_leave_output_empty(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_generate_feedback(NULL, 1, &request, &output));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_generate_feedback(data, 1, NULL, &output));
    request.target_sleep_min = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_generate_feedback(data, 1, &request, &output));
    TEST_ASSERT_NULL(output);
    TEST_ASSERT_EQUAL_INT64(0, scalar("SELECT COUNT(*) FROM feedback;"));
}

static void test_database_history_controls_regeneration(void) {
    generate();
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_data_feedback_mark(data, 1, 3, NK_DATA_FEEDBACK_SHOWN, request.generated_ms + 1));
    release_output();
    request.generated_ms += 2;
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_11, output->selection.home.rule);
    release_output();
    request.generated_ms += INT64_C(3) * 86400000;
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, output->selection.home.rule);
}

static void test_old_measurements_age_out_of_seven_day_rules(void) {
    request.generated_ms += INT64_C(8) * 86400000;
    generate();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_09, output->selection.home.rule);
    TEST_ASSERT_TRUE(output->selection.home.is_fallback);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_generate_select_and_save);
    RUN_TEST(test_empty_selection_keeps_operation_history);
    RUN_TEST(test_failed_batch_restores_all_previous_rows);
    RUN_TEST(test_stale_generation_and_caller_transaction);
    RUN_TEST(test_unavailable_versions_use_generic_fallback);
    RUN_TEST(test_fewer_than_three_nights);
    RUN_TEST(test_escaped_sound_name_round_trips_as_json);
    RUN_TEST(test_missing_name_candidate_is_not_selected);
    RUN_TEST(test_metadata_capacity_failure_rolls_back);
    RUN_TEST(test_invalid_requests_leave_output_empty);
    RUN_TEST(test_database_history_controls_regeneration);
    RUN_TEST(test_old_measurements_age_out_of_seven_day_rules);
    return UNITY_END();
}
