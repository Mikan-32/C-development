#include "render.h"
#include "unity.h"

#include <math.h>
#include <string.h>

static const nk_feedback_text_value defaults[] = {{"earliest", "23:00"},
                                                  {"latest", "1:00"},
                                                  {"range", "2時間"},
                                                  {"median", "0:00"},
                                                  {"reminder", "23:30"},
                                                  {"diff", "10分"},
                                                  {"weekday_median", "23:00"},
                                                  {"weekend_median", "0:00"},
                                                  {"target", "7時間"},
                                                  {"short", "30分"},
                                                  {"n", "3"},
                                                  {"avg_tst", "6時間30分"},
                                                  {"suggest_bed", "23:45"},
                                                  {"with_sol", "15分"},
                                                  {"n_with", "3"},
                                                  {"without_sol", "25分"},
                                                  {"n_without", "4"},
                                                  {"sound_name", "波の音"},
                                                  {"wake_times", "6:00、6:10"},
                                                  {"light_times", "5:50、6:00"},
                                                  {"alarm", "7:00"},
                                                  {"avg", "80"}};
static nk_feedback_text_value values[sizeof(defaults) / sizeof(defaults[0])];
static nk_feedback_message result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    memcpy(values, defaults, sizeof(values));
    result = (nk_feedback_message){0};
}

void tearDown(void) {
}

static void set_value(const char *name, const char *value) {
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        if (strcmp(values[i].name, name) == 0) {
            values[i].value = value;
            return;
        }
    }
    TEST_FAIL_MESSAGE("Unknown test value");
}

static void render(nk_feedback_rule rule, nk_feedback_variant variant) {
    nk_feedback_choice choice = {rule, variant, 0};
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_feedback_render(&choice, values, sizeof(values) / sizeof(values[0]), &result));
}

static void test_clock_format_and_midnight_rounding(void) {
    const double minutes[] = {12.0, 1452.0, -1428.0, 1439.5, 12.4, 12.5};
    const char *expected[] = {"0:12", "0:12", "0:12", "0:00", "0:12", "0:13"};
    char text[32];
    for (size_t i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_format_clock(minutes[i], text, sizeof(text)));
        TEST_ASSERT_EQUAL_STRING(expected[i], text);
    }
}

static void test_duration_format(void) {
    const double minutes[] = {0.0, 10.0, 60.0, 70.0, 90.4, 90.5};
    const char *expected[] = {"0分", "10分", "1時間", "1時間10分", "1時間30分", "1時間31分"};
    char text[64];
    for (size_t i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_format_duration(minutes[i], text, sizeof(text)));
        TEST_ASSERT_EQUAL_STRING(expected[i], text);
    }
}

static void test_invalid_format_input_preserves_output(void) {
    char text[32] = "unchanged";
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_format_clock(NAN, text, sizeof(text)));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_format_duration(-1.0, text, sizeof(text)));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_feedback_format_duration(INFINITY, text, sizeof(text)));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_format_clock(0.0, NULL, 32));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_format_clock(0.0, text, 0));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_format_clock(12.0, text, 4));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_format_duration(70.0, text, 4));
    TEST_ASSERT_EQUAL_STRING("unchanged", text);
}

static void test_fb01_fills_body_evidence_and_steps(void) {
    render(NK_FB_RULE_01, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_STRING("FB-01", result.rule_id);
    TEST_ASSERT_EQUAL_INT(3, result.priority);
    TEST_ASSERT_EQUAL_STRING("この 1 週間、寝ついた時刻は 23:00〜1:00 と、2時間 の幅がありました。"
                             "毎晩の時刻が近いほど、体内時計が整いやすくなります。",
                             result.body);
    TEST_ASSERT_EQUAL_INT(3, result.evidence_count);
    TEST_ASSERT_EQUAL_STRING("寝ついた時刻の中央値", result.evidence[0].name);
    TEST_ASSERT_EQUAL_STRING("0:00", result.evidence[0].value);
    TEST_ASSERT_EQUAL_INT(3, result.step_count);
    TEST_ASSERT_NOT_NULL(strstr(result.steps[2], "23:30"));
}

static void assert_expanded(const char *text) {
    TEST_ASSERT_NULL(strchr(text, '{'));
    TEST_ASSERT_NULL(strchr(text, '}'));
}

static void test_all_fifteen_templates_expand(void) {
    int rendered = 0;
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        for (int variant = NK_FB_VARIANT_DEFAULT; variant <= NK_FB_VARIANT_TARGET; ++variant) {
            if (nk_feedback_get_template((nk_feedback_rule)rule, (nk_feedback_variant)variant) ==
                NULL) {
                continue;
            }
            set_value("diff", rule == NK_FB_RULE_11 ? "5" : "10分");
            render((nk_feedback_rule)rule, (nk_feedback_variant)variant);
            assert_expanded(result.title);
            assert_expanded(result.body);
            for (size_t i = 0; i < result.evidence_count; ++i) {
                assert_expanded(result.evidence[i].name);
                assert_expanded(result.evidence[i].value);
            }
            for (size_t i = 0; i < result.step_count; ++i) {
                assert_expanded(result.steps[i]);
            }
            ++rendered;
        }
    }
    TEST_ASSERT_EQUAL_INT(15, rendered);
}

static void test_static_template_needs_no_values(void) {
    nk_feedback_choice choice = {NK_FB_RULE_12, NK_FB_VARIANT_DEFAULT, 0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_render(&choice, NULL, 0, &result));
    TEST_ASSERT_EQUAL_INT(0, result.evidence_count);
    TEST_ASSERT_EQUAL_INT(0, result.step_count);
    TEST_ASSERT_NOT_NULL(strstr(result.body, "相談することもできます"));
}

static void test_missing_value_is_not_replaced_by_zero(void) {
    nk_feedback_choice choice = {NK_FB_RULE_01, NK_FB_VARIANT_DEFAULT, 0};
    strcpy(result.title, "unchanged");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_render(&choice, NULL, 0, &result));
    TEST_ASSERT_EQUAL_STRING("unchanged", result.title);
}

static void test_long_text_is_not_truncated(void) {
    char long_name[NK_FB_TEXT_CAPACITY + 1];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    set_value("sound_name", long_name);
    nk_feedback_choice choice = {NK_FB_RULE_05, NK_FB_VARIANT_DEFAULT, 0};
    strcpy(result.title, "unchanged");
    TEST_ASSERT_EQUAL_INT(
        NK_ERROR_FORMAT,
        nk_feedback_render(&choice, values, sizeof(values) / sizeof(values[0]), &result));
    TEST_ASSERT_EQUAL_STRING("unchanged", result.title);
}

static void test_values_are_literal_and_output_owns_copy(void) {
    char sound_name[32] = "波%s{n}";
    set_value("sound_name", sound_name);
    render(NK_FB_RULE_05, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_STRING("今夜も「波%s{n}」を使う", result.steps[0]);
    sound_name[0] = '\0';
    TEST_ASSERT_EQUAL_STRING("今夜も「波%s{n}」を使う", result.steps[0]);
}

static void test_fallback_omits_connection_prompt(void) {
    nk_feedback_choice choice = {NK_FB_RULE_09, NK_FB_VARIANT_DEFAULT, 0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_render(&choice, NULL, 0, &result));
    TEST_ASSERT_EQUAL_INT(2, result.step_count);
    choice.is_fallback = 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_render(&choice, NULL, 0, &result));
    TEST_ASSERT_EQUAL_INT(1, result.step_count);
    TEST_ASSERT_EQUAL_STRING("朝はカーテンを開けてから身支度をする", result.steps[0]);
}

static void test_invalid_render_arguments(void) {
    nk_feedback_choice choice = {NK_FB_RULE_09, NK_FB_VARIANT_DEFAULT, 0};
    nk_feedback_text_value duplicate[] = {{"n", "1"}, {"n", "2"}};
    nk_feedback_text_value bad_name[] = {{"{n}", "1"}};
    nk_feedback_text_value absent[] = {{"n", NULL}};
    nk_feedback_text_value empty[] = {{"n", ""}};
    strcpy(result.title, "unchanged");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(NULL, NULL, 0, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, NULL, 0, NULL));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, NULL, 1, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, values, 33, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, duplicate, 2, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, bad_name, 1, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, absent, 1, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, empty, 1, &result));
    choice.rule = NK_FB_RULE_NONE;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, NULL, 0, &result));
    choice.rule = NK_FB_RULE_01;
    choice.is_fallback = 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_render(&choice, NULL, 0, &result));
    TEST_ASSERT_EQUAL_STRING("unchanged", result.title);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_clock_format_and_midnight_rounding);
    RUN_TEST(test_duration_format);
    RUN_TEST(test_invalid_format_input_preserves_output);
    RUN_TEST(test_fb01_fills_body_evidence_and_steps);
    RUN_TEST(test_all_fifteen_templates_expand);
    RUN_TEST(test_static_template_needs_no_values);
    RUN_TEST(test_missing_value_is_not_replaced_by_zero);
    RUN_TEST(test_long_text_is_not_truncated);
    RUN_TEST(test_values_are_literal_and_output_owns_copy);
    RUN_TEST(test_fallback_omits_connection_prompt);
    RUN_TEST(test_invalid_render_arguments);
    return UNITY_END();
}
