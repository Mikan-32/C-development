#include "advice.h"
#include "unity.h"

#include <string.h>

static nk_feedback_night nights[NK_FB_NIGHT_CAPACITY];
static nk_feedback_rule_input input;
static nk_feedback_advice_context context;
static nk_feedback_advice result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_feedback_rule_input){.nights = nights, .night_count = 7, .target_sleep_min = 420};
    context = (nk_feedback_advice_context){0};
    result = (nk_feedback_advice){0};
    for (int i = 0; i < NK_FB_NIGHT_CAPACITY; ++i) {
        nights[i] = (nk_feedback_night){.days_ago = i,
                                        .quality = NK_ANALYSIS_QUALITY_OK,
                                        .onset_clock_min = {1, 1410.0},
                                        .tst_min = {1, 420.0},
                                        .sol_min = {1, 20.0}};
        context.nights[i] = (nk_feedback_night_detail){.days_ago = i, .bed_clock_min = {1, 1390.0}};
    }
}

void tearDown(void) {
}

static void build(nk_feedback_rule rule, nk_feedback_variant variant) {
    nk_feedback_choice choice = {rule, variant, 0};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_build_advice(&input, &choice, &context, &result));
}

static void test_fb01_midnight_range_and_notification_proposal(void) {
    input.night_count = 4;
    const double times[] = {1380.0, 1470.0, 1410.0, 1440.0};
    for (size_t i = 0; i < 4; ++i) {
        nights[i].onset_clock_min.value = times[i];
    }
    build(NK_FB_RULE_01, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "23:00〜0:30"));
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "1時間30分"));
    TEST_ASSERT_EQUAL_STRING("23:45", result.message.evidence[0].value);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_SET_REMINDER, result.action.type);
    TEST_ASSERT_EQUAL_INT(1425, result.action.value);
    TEST_ASSERT_TRUE(result.action.requires_confirmation);
}

static void test_fb02_uses_separate_medians(void) {
    input.night_count = 3;
    for (size_t i = 0; i < 3; ++i) {
        nights[i].weekend = (nk_optional_int){1, i == 2};
    }
    nights[2].onset_clock_min.value = 1470.0;
    build(NK_FB_RULE_02, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "1時間"));
    TEST_ASSERT_EQUAL_STRING("23:30", result.message.evidence[0].value);
    TEST_ASSERT_EQUAL_STRING("0:30", result.message.evidence[1].value);
}

static void test_fb03_uses_recorded_values_and_bedtime(void) {
    const double sleep[] = {390.0, 380.0, 390.0, 400.0, 420.0, 450.0};
    for (size_t i = 0; i < 6; ++i) {
        nights[i].tst_min.value = sleep[i];
    }
    nights[6].tst_min.has_value = 0;
    build(NK_FB_RULE_03, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "平均で 30分"));
    TEST_ASSERT_EQUAL_STRING("4／7 夜", result.message.evidence[0].value);
    TEST_ASSERT_EQUAL_STRING("6時間45分", result.message.evidence[1].value);
    TEST_ASSERT_NOT_NULL(strstr(result.message.steps[0], "22:55"));
    TEST_ASSERT_EQUAL_INT(1375, result.action.value);
    TEST_ASSERT_TRUE(result.action.requires_confirmation);
}

static void test_fb04_excludes_insufficient_and_previous_week(void) {
    input.night_count = 14;
    for (size_t i = 0; i < 4; ++i) {
        nights[i].sol_min.value = 45.0;
    }
    nights[3].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    nights[7].sol_min.value = 45.0;
    build(NK_FB_RULE_04, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "3 夜"));
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_OPEN_SOUND, result.action.type);
    TEST_ASSERT_FALSE(result.action.requires_confirmation);
}

static void prepare_sound(void) {
    for (size_t i = 0; i < 7; ++i) {
        nights[i].sound = (nk_optional_int){1, i < 3};
        nights[i].sol_min.value = i < 3 ? 15.0 : 25.0;
    }
    context.nights[0].sound_name = "波の音";
}

static void test_fb05_means_and_recorded_sound_name(void) {
    prepare_sound();
    build(NK_FB_RULE_05, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "平均 10分"));
    TEST_ASSERT_EQUAL_STRING("15分（3 夜）", result.message.evidence[0].value);
    TEST_ASSERT_EQUAL_STRING("25分（4 夜）", result.message.evidence[1].value);
    TEST_ASSERT_EQUAL_STRING("今夜も「波の音」を使う", result.message.steps[0]);
}

static void test_fb06_counts_nights_not_events(void) {
    nights[0].noise_awakenings = (nk_optional_int){1, 2};
    nights[1].noise_awakenings = (nk_optional_int){1, 5};
    build(NK_FB_RULE_06, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "2 夜"));
}

static void prepare_light(void) {
    for (size_t i = 0; i < 2; ++i) {
        nights[i].wake_early_min = (nk_optional_double){1, 30.0};
        nights[i].light_rise_lx = (nk_optional_double){1, 10.0};
        context.nights[i].wake_clock_min = (nk_optional_double){1, 360.0 + 10.0 * i};
        context.nights[i].light_clock_min = (nk_optional_double){1, i ? 360.0 : 345.0};
    }
    context.alarm_clock_min = (nk_optional_double){1, 420.0};
}

static void test_fb07_uses_recorded_clock_pairs(void) {
    prepare_light();
    input.curtain_connected = (nk_optional_int){1, 1};
    context.automode_on = (nk_optional_int){1, 1};
    build(NK_FB_RULE_07, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_STRING("6:00、6:10", result.message.evidence[0].value);
    TEST_ASSERT_EQUAL_STRING("5:45、6:00", result.message.evidence[1].value);
    TEST_ASSERT_NOT_NULL(strstr(result.message.steps[0], "7:00"));
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_SET_CURTAIN_LEAD, result.action.type);
    TEST_ASSERT_EQUAL_INT(0, result.action.value);
}

static void test_fb08_action_depends_on_automode(void) {
    input.curtain_connected = (nk_optional_int){1, 1};
    input.curtain_before_alarm = (nk_optional_int){1, 0};
    for (size_t i = 0; i < 3; ++i) {
        nights[i].snoozes = (nk_optional_int){1, 2};
    }
    context.automode_on = (nk_optional_int){1, 1};
    build(NK_FB_RULE_08, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_SET_CURTAIN_LEAD, result.action.type);
    TEST_ASSERT_EQUAL_INT(10, result.action.value);

    context.automode_on.value = 0;
    context.alarm_clock_min = (nk_optional_double){1, 5.0};
    build(NK_FB_RULE_08, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_SET_CURTAIN_OPEN, result.action.type);
    TEST_ASSERT_EQUAL_INT(1435, result.action.value);
    TEST_ASSERT_TRUE(result.action.requires_confirmation);

    context.automode_on.has_value = 0;
    build(NK_FB_RULE_08, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_NONE, result.action.type);
}

static void test_fb09_normal_and_generic_fallback(void) {
    input.curtain_connected = (nk_optional_int){1, 0};
    build(NK_FB_RULE_09, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_OPEN_CURTAIN_SETUP, result.action.type);

    input.curtain_connected.value = 1;
    nk_feedback_choice choice = {NK_FB_RULE_09, NK_FB_VARIANT_DEFAULT, 1};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_build_advice(&input, &choice, NULL, &result));
    TEST_ASSERT_EQUAL_INT(1, result.message.step_count);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_NONE, result.action.type);
}

static void test_fb10_counts_recorded_snore_nights(void) {
    for (size_t i = 0; i < 3; ++i) {
        nights[i].snore_min = (nk_optional_double){1, 30.0};
    }
    build(NK_FB_RULE_10, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_NOT_NULL(strstr(result.message.body, "3 夜"));
}

static void test_fb11_all_three_variants(void) {
    input.night_count = 14;
    for (size_t i = 0; i < 14; ++i) {
        nights[i].score = (nk_optional_int){1, i < 7 ? 80 : 74};
    }
    build(NK_FB_RULE_11, NK_FB_VARIANT_SCORE_UP);
    TEST_ASSERT_NOT_NULL(strstr(result.message.title, "平均 80.0"));
    TEST_ASSERT_NOT_NULL(strstr(result.message.title, "6.0 点"));

    for (size_t i = 0; i < 14; ++i) {
        nights[i].score.has_value = 0;
    }
    build(NK_FB_RULE_11, NK_FB_VARIANT_REGULAR);
    TEST_ASSERT_NOT_NULL(strstr(result.message.title, "幅 0分"));

    for (size_t i = 0; i < 7; ++i) {
        nights[i].onset_clock_min.value = 1380.0 + 15.0 * i;
    }
    build(NK_FB_RULE_11, NK_FB_VARIANT_TARGET);
    TEST_ASSERT_NOT_NULL(strstr(result.message.title, "7 夜"));
}

static void test_fb12_and_fb13_static_messages(void) {
    input.night_count = 10;
    for (size_t i = 0; i < 7; ++i) {
        nights[i].sol_min.value = 45.0;
    }
    build(NK_FB_RULE_12, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_NONE, result.action.type);

    nights[0].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    nights[0].reasons = NK_ANALYSIS_Q05;
    nights[1].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    nights[1].reasons = NK_ANALYSIS_Q07;
    build(NK_FB_RULE_13, NK_FB_VARIANT_DEFAULT);
    TEST_ASSERT_EQUAL_INT(NK_FB_ACTION_OPEN_PLACEMENT_CHECK, result.action.type);
}

static void test_missing_bedtime_and_sound_do_not_create_values(void) {
    for (size_t i = 0; i < 7; ++i) {
        nights[i].tst_min.value = 390.0;
        context.nights[i].bed_clock_min.has_value = 0;
    }
    nk_feedback_choice choice = {NK_FB_RULE_03, NK_FB_VARIANT_DEFAULT, 0};
    strcpy(result.message.title, "unchanged");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));

    prepare_sound();
    context.nights[0].sound_name = NULL;
    choice.rule = NK_FB_RULE_05;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));
    TEST_ASSERT_EQUAL_STRING("unchanged", result.message.title);
}

static void test_light_requires_known_times_inside_twenty_minutes(void) {
    prepare_light();
    nk_feedback_choice choice = {NK_FB_RULE_07, NK_FB_VARIANT_DEFAULT, 0};
    context.nights[0].light_clock_min.has_value = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));

    context.nights[0].light_clock_min = (nk_optional_double){1, 339.9};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));

    context.nights[0].wake_clock_min.value = 5.0;
    context.nights[0].light_clock_min.value = 1430.0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_build_advice(&input, &choice, &context, &result));
    TEST_ASSERT_NOT_NULL(strstr(result.message.evidence[0].value, "0:05"));
}

static void test_unmatched_rule_and_wrong_record_pair_are_rejected(void) {
    nk_feedback_choice choice = {NK_FB_RULE_01, NK_FB_VARIANT_DEFAULT, 0};
    strcpy(result.message.title, "unchanged");
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));

    choice.rule = NK_FB_RULE_11;
    choice.variant = NK_FB_VARIANT_REGULAR;
    context.nights[0].days_ago = 99;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));
    TEST_ASSERT_EQUAL_STRING("unchanged", result.message.title);
}

static void test_invalid_arguments(void) {
    nk_feedback_choice choice = {NK_FB_RULE_11, NK_FB_VARIANT_REGULAR, 0};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_feedback_build_advice(NULL, &choice, &context, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_feedback_build_advice(&input, NULL, &context, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_feedback_build_advice(&input, &choice, &context, NULL));

    context.automode_on = (nk_optional_int){1, 2};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_feedback_build_advice(&input, &choice, &context, &result));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fb01_midnight_range_and_notification_proposal);
    RUN_TEST(test_fb02_uses_separate_medians);
    RUN_TEST(test_fb03_uses_recorded_values_and_bedtime);
    RUN_TEST(test_fb04_excludes_insufficient_and_previous_week);
    RUN_TEST(test_fb05_means_and_recorded_sound_name);
    RUN_TEST(test_fb06_counts_nights_not_events);
    RUN_TEST(test_fb07_uses_recorded_clock_pairs);
    RUN_TEST(test_fb08_action_depends_on_automode);
    RUN_TEST(test_fb09_normal_and_generic_fallback);
    RUN_TEST(test_fb10_counts_recorded_snore_nights);
    RUN_TEST(test_fb11_all_three_variants);
    RUN_TEST(test_fb12_and_fb13_static_messages);
    RUN_TEST(test_missing_bedtime_and_sound_do_not_create_values);
    RUN_TEST(test_light_requires_known_times_inside_twenty_minutes);
    RUN_TEST(test_unmatched_rule_and_wrong_record_pair_are_rejected);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
