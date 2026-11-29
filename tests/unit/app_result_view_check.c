#include "data_feedback.h"
#include "data_internal.h"
#include "result_view.h"
#include "unity.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_TEST_KEY    "result-view-unit-test-key"
#define NK_TEST_END_MS INT64_C(25200000)

static nk_data *data;
static nk_app_night_analysis analysis;
static nk_app_analysis_options options;
static char text[NK_APP_RESULT_TEXT_CAPACITY];

void setUp(void);
void tearDown(void);

static void sql(const char *command) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK,
                                  sqlite3_exec(data->database, command, NULL, NULL, NULL),
                                  sqlite3_errmsg(data->database));
}

static void analyze(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_analyze_night(data, 1, &options, &analysis));
}

static void format(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_format_night_result(&analysis, text, sizeof(text)));
}

void setUp(void) {
    data = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&data, ":memory:", NK_TEST_KEY, strlen(NK_TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(data));
    sql("INSERT INTO session(id,start_ms,end_ms,tz_min,target_sleep_min,mic_used,light_used,"
        "placement,night_date,end_reason,app_ver,algo_ver) VALUES"
        "(1,0,25200000,540,420,0,0,'OK','1970-01-01','USER_STOP','test','capture-test');"
        "WITH RECURSIVE indices(idx) AS (VALUES(0) UNION ALL SELECT idx+1 FROM indices WHERE "
        "idx<839) INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,posture,flags) "
        "SELECT 1,idx,1,0,0,0,0 FROM indices;");
    options = (nk_app_analysis_options){.computed_ms = NK_TEST_END_MS + 1};
    analyze();
    text[0] = '\0';
}

void tearDown(void) {
    if (data != NULL) {
        TEST_ASSERT_NULL(sqlite3_next_stmt(data->database, NULL));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(data));
        data = NULL;
    }
}

static void test_complete_result_and_recorded_timezone(void) {
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "1970-01-01 の計測"));
    TEST_ASSERT_NOT_NULL(strstr(text, "スコア: 100点（とても良い）"));
    TEST_ASSERT_NOT_NULL(strstr(text, "睡眠時間（推定）: 7時間"));
    TEST_ASSERT_NOT_NULL(strstr(text, "寝ついた時刻（推定）: 9:00"));
    TEST_ASSERT_NOT_NULL(strstr(text, "最後に目覚めた時刻（推定）: 16:00"));
    TEST_ASSERT_NOT_NULL(strstr(text, "深い眠り（参考値）"));
    TEST_ASSERT_NOT_NULL(strstr(text, "規則性: 未算出"));
    TEST_ASSERT_NOT_NULL(strstr(text, "いびき: この夜は記録していません"));
    TEST_ASSERT_NOT_NULL(strstr(text, "呼吸数: この夜は記録していません"));
}

static void test_insufficient_result_is_reference_and_hides_breakdown(void) {
    sql("DELETE FROM epoch WHERE idx>=240; UPDATE session SET end_ms=7200000 WHERE id=1;");
    analyze();
    analysis.visibility.show_stage_breakdown = 1;
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "点（参考値）"));
    TEST_ASSERT_NOT_NULL(strstr(text, "睡眠時間（参考値）: 2時間"));
    TEST_ASSERT_NULL(strstr(text, "とても良い"));
    TEST_ASSERT_NULL(strstr(text, "深い眠り"));
    TEST_ASSERT_NULL(strstr(text, "浅い眠り"));
}

static void test_failed_quality_hides_even_supplied_estimates(void) {
    sql("DELETE FROM epoch WHERE idx>=58; UPDATE session SET end_ms=1740000 WHERE id=1;");
    analyze();
    analysis.visibility.show_score = 1;
    analysis.visibility.show_metrics = 1;
    analysis.visibility.show_stage_breakdown = 1;
    analysis.visibility.show_snore = 1;
    analysis.visibility.show_breath = 1;
    analysis.score.score = (nk_optional_int){1, 100};
    analysis.score.usable_weight = 100;
    analysis.metrics.tst_min = (nk_optional_double){1, 999};
    analysis.audio.breath_bpm = (nk_optional_double){1, 20};
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "スコア: 未算出"));
    TEST_ASSERT_NOT_NULL(strstr(text, "30分に届かなかった"));
    TEST_ASSERT_NULL(strstr(text, "100点"));
    TEST_ASSERT_NULL(strstr(text, "999"));
    TEST_ASSERT_NULL(strstr(text, "深い眠り"));
    TEST_ASSERT_NULL(strstr(text, "20.0回/分"));
}

static void test_offbed_suppresses_score(void) {
    sql("UPDATE epoch SET flags=4;");
    analyze();
    analysis.visibility.show_score = 1;
    analysis.score.score = (nk_optional_int){1, 100};
    analysis.score.usable_weight = 100;
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "スコア: 未算出"));
    TEST_ASSERT_NOT_NULL(strstr(text, "マットレス"));
    TEST_ASSERT_NULL(strstr(text, "100点"));
}

static void test_zero_and_missing_are_distinct(void) {
    analysis.stages.quality.reasons &= ~NK_ANALYSIS_Q01;
    analysis.visibility.show_snore = 1;
    analysis.visibility.show_breath = 1;
    analysis.audio.snore_min = (nk_optional_double){1, 0};
    analysis.audio.breath_bpm = (nk_optional_double){1, 14.2};
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "寝つくまで（推定）: 0分"));
    TEST_ASSERT_NOT_NULL(strstr(text, "いびき: 0分"));
    TEST_ASSERT_NOT_NULL(strstr(text, "14.2回/分"));
    analysis.metrics.sol_min.has_value = 0;
    analysis.audio.snore_min.has_value = 0;
    analysis.audio.breath_bpm.has_value = 0;
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "寝つくまで（推定）: 未算出"));
    TEST_ASSERT_NOT_NULL(strstr(text, "いびき: この夜は記録していません"));
    TEST_ASSERT_NULL(strstr(text, "いびき: 0分"));
}

static void test_clock_rounding_and_negative_offset(void) {
    analysis.metrics.onset_ms = INT64_C(86370000);
    analysis.metrics.final_wake_ms = INT64_C(86430000);
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "寝ついた時刻（推定）: 9:00"));
    TEST_ASSERT_NOT_NULL(strstr(text, "最後に目覚めた時刻（推定）: 9:01"));
    analysis.tz_min = -60;
    analysis.metrics.onset_ms = 0;
    analysis.metrics.final_wake_ms = 60000;
    format();
    TEST_ASSERT_NOT_NULL(strstr(text, "寝ついた時刻（推定）: 23:00"));
}

static void test_format_errors_leave_output_unchanged(void) {
    char small[8] = "KEEP";
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_app_format_night_result(&analysis, small, sizeof(small)));
    TEST_ASSERT_EQUAL_STRING("KEEP", small);
    analysis.metrics.se.value = NAN;
    strcpy(text, "KEEP");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_app_format_night_result(&analysis, text, sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("KEEP", text);
}

static void test_feedback_text_keeps_values_and_steps(void) {
    nk_feedback_advice advice = {0};
    nk_feedback_choice choice = {.rule = NK_FB_RULE_09, .is_fallback = 1};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_render(&choice, NULL, 0, &advice.message));
    strcpy(advice.message.body, "%s {value} 音源🙂");
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_format_feedback(&advice, text, sizeof(text)));
    TEST_ASSERT_NOT_NULL(strstr(text, "%s {value} 音源🙂"));
    TEST_ASSERT_NOT_NULL(strstr(text, "できること"));
    TEST_ASSERT_EQUAL_INT(1, advice.message.step_count);
    advice.message.evidence_count = 4;
    strcpy(text, "KEEP");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_app_format_feedback(&advice, text, sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("KEEP", text);
}

static void test_pages_preserve_all_utf8_bytes(void) {
    char original[NK_APP_RESULT_TEXT_CAPACITY] = {0};
    char restored[NK_APP_RESULT_TEXT_CAPACITY] = {0};
    size_t length = 0;
    for (size_t i = 0; i < 800; ++i) {
        memcpy(original + length, "あ🙂", strlen("あ🙂"));
        length += strlen("あ🙂");
    }
    original[length] = '\0';
    size_t used = 0;
    int more = 1;
    size_t page = 0;
    while (more) {
        char part[NK_APP_RESULT_PAGE_CAPACITY];
        TEST_ASSERT_EQUAL_INT(NK_OK,
                              nk_app_result_text_page(original, page++, part, sizeof(part), &more));
        size_t size = strlen(part);
        TEST_ASSERT_TRUE(size > 0 && used + size < sizeof(restored));
        memcpy(restored + used, part, size + 1);
        used += size;
    }
    TEST_ASSERT_TRUE(page > 1);
    TEST_ASSERT_EQUAL_STRING(original, restored);
    char part[8] = "KEEP";
    more = 77;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_app_result_text_page(original, page, part, sizeof(part), &more));
    TEST_ASSERT_EQUAL_STRING("KEEP", part);
    TEST_ASSERT_EQUAL_INT(77, more);
}

static void test_paging_handles_newlines_and_rejects_bad_utf8(void) {
    const char *lines = "0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n";
    int more = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_result_text_page(lines, 0, text, sizeof(text), &more));
    TEST_ASSERT_EQUAL_STRING("0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n", text);
    TEST_ASSERT_TRUE(more);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_result_text_page(lines, 1, text, sizeof(text), &more));
    TEST_ASSERT_EQUAL_STRING("10\n", text);
    TEST_ASSERT_FALSE(more);
    const char *bad[] = {"\xc0\xaf", "\xed\xa0\x80", "\xf0\x9f\x99", "\xf4\x90\x80\x80"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        strcpy(text, "KEEP");
        more = 77;
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                              nk_app_result_text_page(bad[i], 0, text, sizeof(text), &more));
        TEST_ASSERT_EQUAL_STRING("KEEP", text);
        TEST_ASSERT_EQUAL_INT(77, more);
    }
}

static void save_feedback(void) {
    nk_data_feedback record = {.session_id = 1, .rule = 9, .generated_ms = analysis.computed_ms};
    strcpy(record.night_date, "1970-01-01");
    strcpy(record.algo_ver, NK_APP_ALGO_VER);
    strcpy(record.values_json, "{\"home\":true,\"list_index\":-1}");
    strcpy(record.message_json, "{}");
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_data_feedback_replace(data, 1, record.generated_ms, &record, 1));
}

static nk_data_feedback_state load_state(void) {
    nk_data_feedback record;
    nk_data_feedback_state state;
    int found = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_get(data, 1, 9, &record, &state, &found));
    TEST_ASSERT_TRUE(found);
    return state;
}

static void test_view_marks_only_current_generation_and_keeps_apply_unknown(void) {
    save_feedback();
    int64_t generated = analysis.computed_ms;
    int allowed = 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_can_show(data, 1, 9, generated - 1, &allowed));
    TEST_ASSERT_FALSE(allowed);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_can_show(data, 1, 9, generated, &allowed));
    TEST_ASSERT_TRUE(allowed);
    nk_data_feedback_state state = load_state();
    TEST_ASSERT_FALSE(state.shown.has_value);
    TEST_ASSERT_FALSE(state.applied.has_value);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark_current(data, 1, 9, generated - 1,
                                                        NK_DATA_FEEDBACK_SHOWN, generated + 1));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark_current(data, 1, 9, generated,
                                                        NK_DATA_FEEDBACK_CLOSED, generated + 1));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_mark_current(
                                     data, 1, 9, generated, NK_DATA_FEEDBACK_SHOWN, generated + 1));
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_data_feedback_mark_current(data, 1, 9, generated,
                                                        NK_DATA_FEEDBACK_CLOSED, generated + 2));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_can_show(data, 1, 9, generated, &allowed));
    TEST_ASSERT_FALSE(allowed);
    state = load_state();
    TEST_ASSERT_EQUAL_INT64(generated + 1, state.shown.value);
    TEST_ASSERT_EQUAL_INT64(generated + 2, state.closed.value);
    TEST_ASSERT_FALSE(state.applied.has_value);
}

static void test_unselected_rows_and_caller_rollback(void) {
    save_feedback();
    int64_t generated = analysis.computed_ms;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_begin(data));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_mark_current(
                                     data, 1, 9, generated, NK_DATA_FEEDBACK_SHOWN, generated + 1));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_transaction_rollback(data));
    nk_data_feedback_state state = load_state();
    TEST_ASSERT_FALSE(state.shown.has_value);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_replace(data, 1, generated + 2, NULL, 0));
    int allowed = 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_feedback_can_show(data, 1, 9, generated + 2, &allowed));
    TEST_ASSERT_FALSE(allowed);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_data_feedback_mark_current(data, 1, 9, generated + 2,
                                                        NK_DATA_FEEDBACK_SHOWN, generated + 3));
    state = load_state();
    TEST_ASSERT_FALSE(state.shown.has_value);
}

static void test_pages_keep_short_result_items_together(void) {
    const char *prefix = "0\n1\n2\n3\n4\n5\n6\n7\n8\n";
    const char *item = "最後に目覚めた時刻（推定）: 未算出\n";
    char original[256];
    int count = snprintf(original, sizeof(original), "%s%s", prefix, item);
    TEST_ASSERT_TRUE(count > 0 && (size_t)count < sizeof(original));
    int more = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_result_text_page(original, 0, text, sizeof(text), &more));
    TEST_ASSERT_EQUAL_STRING(prefix, text);
    TEST_ASSERT_TRUE(more);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_app_result_text_page(original, 1, text, sizeof(text), &more));
    TEST_ASSERT_EQUAL_STRING(item, text);
    TEST_ASSERT_FALSE(more);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_complete_result_and_recorded_timezone);
    RUN_TEST(test_insufficient_result_is_reference_and_hides_breakdown);
    RUN_TEST(test_failed_quality_hides_even_supplied_estimates);
    RUN_TEST(test_offbed_suppresses_score);
    RUN_TEST(test_zero_and_missing_are_distinct);
    RUN_TEST(test_clock_rounding_and_negative_offset);
    RUN_TEST(test_format_errors_leave_output_unchanged);
    RUN_TEST(test_feedback_text_keeps_values_and_steps);
    RUN_TEST(test_pages_preserve_all_utf8_bytes);
    RUN_TEST(test_paging_handles_newlines_and_rejects_bad_utf8);
    RUN_TEST(test_view_marks_only_current_generation_and_keeps_apply_unknown);
    RUN_TEST(test_unselected_rows_and_caller_rollback);
    RUN_TEST(test_pages_keep_short_result_items_together);
    return UNITY_END();
}
