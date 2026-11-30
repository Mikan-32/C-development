#include "data_internal.h"
#include "feedback_inputs.h"
#include "night_analysis.h"
#include "unity.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_KEY "feedback-inputs-unit-test-key"

static nk_data *data;
static nk_data_night_history *history;
static nk_app_feedback_inputs *inputs;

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

static void load(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_history_load(data, 1, NK_APP_ALGO_VER, &history));
}

static void build(const nk_app_feedback_options *options) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_build_feedback_inputs(history, options, &inputs));
}

static void reset_outputs(void) {
    nk_app_feedback_inputs_free(inputs);
    inputs = NULL;
    nk_data_night_history_free(history);
    history = NULL;
}

void setUp(void) {
    data = NULL;
    history = NULL;
    inputs = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    add_night(1, "2026-11-28");
}

void tearDown(void) {
    reset_outputs();
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
}

static void test_defaults_keep_unconnected_sources_unknown(void) {
    analyze(1, 0, 0);
    load();
    int changes = sqlite3_total_changes(data->database);
    build(NULL);
    TEST_ASSERT_EQUAL_INT(changes, sqlite3_total_changes(data->database));
    TEST_ASSERT_EQUAL_INT(1, inputs->night_count);
    TEST_ASSERT_EQUAL_INT(1, inputs->recorded_nights);
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_OK, inputs->nights[0].quality);
    TEST_ASSERT_TRUE(fabs(inputs->nights[0].tst_min.value - 180.0) < 1e-9);
    TEST_ASSERT_TRUE(inputs->nights[0].score.has_value);
    TEST_ASSERT_FALSE(inputs->nights[0].sound.has_value);
    TEST_ASSERT_FALSE(inputs->nights[0].snoozes.has_value);
    TEST_ASSERT_FALSE(inputs->nights[0].noise_awakenings.has_value);
    TEST_ASSERT_FALSE(inputs->nights[0].light_rise_lx.has_value);
    TEST_ASSERT_NULL(inputs->details[0].sound_name);
    TEST_ASSERT_TRUE(fabs(inputs->details[0].bed_clock_min.value - 540.0) < 1e-9);
}

static void test_source_completeness_applies_only_to_matching_session(void) {
    add_night(2, "2026-11-27");
    sql("UPDATE session SET mic_used=1; UPDATE epoch SET mic_cov=1,snore_s=0;");
    analyze(2, 0, 0);
    analyze(1, 0, 0);
    load();
    nk_app_feedback_source source = {.session_id = 2,
                                     .noise_events_complete = 1,
                                     .sound_events_complete = 1,
                                     .alarm_events_complete = 1};
    nk_app_feedback_options options = {.sources = &source, .source_count = 1};
    build(&options);
    TEST_ASSERT_FALSE(inputs->nights[0].sound.has_value);
    TEST_ASSERT_FALSE(inputs->nights[0].snoozes.has_value);
    TEST_ASSERT_FALSE(inputs->nights[0].noise_awakenings.has_value);
    TEST_ASSERT_TRUE(inputs->nights[1].sound.has_value);
    TEST_ASSERT_EQUAL_INT(0, inputs->nights[1].sound.value);
    TEST_ASSERT_TRUE(inputs->nights[1].snoozes.has_value);
    TEST_ASSERT_EQUAL_INT(0, inputs->nights[1].snoozes.value);
    TEST_ASSERT_TRUE(inputs->nights[1].noise_awakenings.has_value);
    TEST_ASSERT_EQUAL_INT(0, inputs->nights[1].noise_awakenings.value);
}

static void test_observed_sound_and_copied_catalog_name(void) {
    analyze(1, 0, 0);
    sql("INSERT INTO event(session_id,t_ms,dur_ms,type,value) SELECT id,start_ms,0,'SOUND_START',0 "
        "FROM session WHERE id=1;");
    load();
    char name[] = "雨の音";
    nk_app_sound_label label = {.sound_id = 0, .name = name};
    nk_app_feedback_options options = {.sounds = &label, .sound_count = 1};
    build(&options);
    TEST_ASSERT_TRUE(inputs->nights[0].sound.has_value);
    TEST_ASSERT_EQUAL_INT(1, inputs->nights[0].sound.value);
    TEST_ASSERT_TRUE(inputs->sound_ids[0].has_value);
    TEST_ASSERT_EQUAL_INT(0, inputs->sound_ids[0].value);
    name[0] = 'x';
    nk_data_night_history_free(history);
    history = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
    data = NULL;
    TEST_ASSERT_EQUAL_STRING("雨の音", inputs->details[0].sound_name);
}

static void test_unknown_sound_id_does_not_use_another_name(void) {
    analyze(1, 0, 0);
    sql("INSERT INTO event(session_id,t_ms,dur_ms,type,value) SELECT id,start_ms,0,'SOUND_START',9 "
        "FROM session WHERE id=1;");
    load();
    nk_app_sound_label label = {.sound_id = 1, .name = "別の音"};
    nk_app_feedback_options options = {.sounds = &label, .sound_count = 1};
    build(&options);
    TEST_ASSERT_EQUAL_INT(9, inputs->sound_ids[0].value);
    TEST_ASSERT_NULL(inputs->details[0].sound_name);
}

static void test_light_and_alarm_observations(void) {
    sql("UPDATE session SET light_used=1,alarm_ms=end_ms+1800000 WHERE id=1;"
        "UPDATE epoch SET lux=CASE WHEN idx>=350 THEN 30 ELSE 10 END WHERE idx>=320;");
    analyze(1, 0, 0);
    sql("INSERT INTO event(session_id,t_ms,dur_ms,type,value) "
        "SELECT id,end_ms,0,'ALARM',2 FROM session WHERE id=1;");
    load();
    nk_app_feedback_source source = {.session_id = 1, .alarm_events_complete = 1};
    nk_app_feedback_options options = {.sources = &source, .source_count = 1};
    build(&options);
    TEST_ASSERT_EQUAL_INT(2, inputs->nights[0].snoozes.value);
    TEST_ASSERT_TRUE(inputs->nights[0].light_rise_lx.has_value);
    TEST_ASSERT_TRUE(fabs(inputs->nights[0].light_rise_lx.value - 20.0) < 1e-9);
    TEST_ASSERT_TRUE(fabs(inputs->nights[0].wake_early_min.value - 30.0) < 1e-9);
    TEST_ASSERT_TRUE(inputs->details[0].light_clock_min.has_value);
}

static void test_noise_event_needs_confirmed_complete_source(void) {
    sql("UPDATE session SET mic_used=1 WHERE id=1;"
        "UPDATE epoch SET mic_cov=1,snore_s=0;"
        "UPDATE epoch SET move_n=30 WHERE idx BETWEEN 100 AND 105;");
    analyze(1, 0, 0);
    nk_data_night_result stored;
    int found = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_night_result_get(data, 1, &stored, &found));
    TEST_ASSERT_EQUAL_INT(1, found);
    size_t wake = 1;
    while (wake < stored.stage_count && stored.hypnogram[wake] != NK_STAGE_WAKE) {
        ++wake;
    }
    TEST_ASSERT_TRUE(wake < stored.stage_count);
    nk_event_record event = {.session_id = 1,
                             .t_ms = scalar("SELECT start_ms FROM session WHERE id=1;") +
                                     (int64_t)wake * 30000 - 60000,
                             .type = NK_EVENT_NOISE};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_event_insert(data, &event));
    load();
    nk_app_feedback_source source = {.session_id = 1, .noise_events_complete = 1};
    nk_app_feedback_options options = {.sources = &source, .source_count = 1};
    build(&options);
    TEST_ASSERT_TRUE(inputs->nights[0].noise_awakenings.has_value);
    TEST_ASSERT_EQUAL_INT(1, inputs->nights[0].noise_awakenings.value);
    nk_app_feedback_inputs_free(inputs);
    inputs = NULL;
    build(NULL);
    TEST_ASSERT_FALSE(inputs->nights[0].noise_awakenings.has_value);
}

static void test_short_failed_offbed_and_explicit_failure(void) {
    sql("DELETE FROM epoch WHERE idx>=240; UPDATE session SET end_ms=start_ms+7200000 WHERE id=1;");
    analyze(1, 0, 0);
    load();
    build(NULL);
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_INSUFFICIENT, inputs->nights[0].quality);
    TEST_ASSERT_TRUE(inputs->nights[0].score.has_value);
    reset_outputs();
    sql("UPDATE epoch SET flags=4;");
    analyze(1, 0, 0);
    load();
    build(NULL);
    TEST_ASSERT_TRUE(inputs->nights[0].reasons & NK_ANALYSIS_Q07);
    TEST_ASSERT_FALSE(inputs->nights[0].score.has_value);
    reset_outputs();
    analyze(1, 1, 0);
    load();
    build(NULL);
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_FAILED, inputs->nights[0].quality);
    TEST_ASSERT_TRUE(inputs->nights[0].reasons & NK_ANALYSIS_Q02);
    TEST_ASSERT_FALSE(inputs->nights[0].tst_min.has_value);
    reset_outputs();
    analyze(1, 0, 1);
    load();
    build(NULL);
    TEST_ASSERT_TRUE(inputs->nights[0].reasons & NK_ANALYSIS_Q11);
}

static void test_corrupt_saved_analysis_is_rejected(void) {
    analyze(1, 0, 0);
    load();
    nk_data_night_result *record = &history->nights[0].result;
    record->metrics[NK_NIGHT_TST].value += 1.0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_build_feedback_inputs(history, NULL, &inputs));
    TEST_ASSERT_NULL(inputs);
    record->metrics[NK_NIGHT_TST].value -= 1.0;
    uint8_t saved = record->hypnogram[0];
    record->hypnogram[0] = NK_STAGE_WAKE;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_build_feedback_inputs(history, NULL, &inputs));
    TEST_ASSERT_NULL(inputs);
    record->hypnogram[0] = saved;
    strcpy(record->algo_ver, "old");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_build_feedback_inputs(history, NULL, &inputs));
}

static void test_invalid_options_and_output_arguments(void) {
    analyze(1, 0, 0);
    load();
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_build_feedback_inputs(NULL, NULL, &inputs));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_build_feedback_inputs(history, NULL, NULL));
    nk_app_feedback_source sources[2] = {{.session_id = 1}, {.session_id = 1}};
    nk_app_feedback_options options = {.sources = sources, .source_count = 2};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_build_feedback_inputs(history, &options, &inputs));
    options.source_count = 1;
    sources[0].sound_events_complete = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_build_feedback_inputs(history, &options, &inputs));
    nk_app_sound_label labels[2] = {{0, "音1"}, {0, "音2"}};
    options = (nk_app_feedback_options){.sounds = labels, .sound_count = 2};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_build_feedback_inputs(history, &options, &inputs));
    labels[0].name = "";
    options.sound_count = 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_build_feedback_inputs(history, &options, &inputs));
    char long_name[NK_APP_SOUND_NAME_CAPACITY + 1];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    labels[0].name = long_name;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_app_build_feedback_inputs(history, &options, &inputs));
    build(NULL);
    nk_app_feedback_inputs *original = inputs;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_app_build_feedback_inputs(history, NULL, &inputs));
    TEST_ASSERT_EQUAL_PTR(original, inputs);
}

static void test_calendar_order_and_partial_failure(void) {
    add_night(2, "2026-11-01");
    analyze(2, 0, 0);
    analyze(1, 0, 0);
    load();
    build(NULL);
    TEST_ASSERT_EQUAL_INT(27, inputs->nights[1].days_ago);
    TEST_ASSERT_EQUAL_INT(27, inputs->details[1].days_ago);
    nk_app_feedback_inputs_free(inputs);
    inputs = NULL;
    history->nights[1].result.metrics[NK_NIGHT_SOL].value += 1.0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_build_feedback_inputs(history, NULL, &inputs));
    TEST_ASSERT_NULL(inputs);
    history->nights[1].days_ago = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_build_feedback_inputs(history, NULL, &inputs));
}

static void test_empty_history_and_recorded_count(void) {
    analyze(1, 0, 0);
    sql("UPDATE night_result SET algo_ver='old';");
    load();
    build(NULL);
    TEST_ASSERT_EQUAL_INT(0, inputs->night_count);
    TEST_ASSERT_EQUAL_INT(1, inputs->recorded_nights);
}

static void test_inputs_feed_rules_and_advice(void) {
    add_night(2, "2026-11-27");
    add_night(3, "2026-11-26");
    analyze(3, 0, 0);
    analyze(2, 0, 0);
    analyze(1, 0, 0);
    load();
    build(NULL);
    nk_feedback_rule_input request = {
        .nights = inputs->nights, .night_count = inputs->night_count, .target_sleep_min = 420};
    nk_feedback_rule_result rules;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_evaluate_rules(&request, &rules));
    TEST_ASSERT_TRUE(rules.matched[NK_FB_RULE_03]);
    nk_feedback_advice_context context = {0};
    memcpy(context.nights, inputs->details, sizeof(context.nights));
    nk_feedback_choice choice = {.rule = NK_FB_RULE_03};
    nk_feedback_advice advice;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_build_advice(&request, &choice, &context, &advice));
    TEST_ASSERT_EQUAL_STRING("FB-03", advice.message.rule_id);
    TEST_ASSERT_NOT_NULL(strstr(advice.message.body, "15"));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults_keep_unconnected_sources_unknown);
    RUN_TEST(test_source_completeness_applies_only_to_matching_session);
    RUN_TEST(test_observed_sound_and_copied_catalog_name);
    RUN_TEST(test_unknown_sound_id_does_not_use_another_name);
    RUN_TEST(test_light_and_alarm_observations);
    RUN_TEST(test_noise_event_needs_confirmed_complete_source);
    RUN_TEST(test_short_failed_offbed_and_explicit_failure);
    RUN_TEST(test_corrupt_saved_analysis_is_rejected);
    RUN_TEST(test_invalid_options_and_output_arguments);
    RUN_TEST(test_calendar_order_and_partial_failure);
    RUN_TEST(test_empty_history_and_recorded_count);
    RUN_TEST(test_inputs_feed_rules_and_advice);
    return UNITY_END();
}
