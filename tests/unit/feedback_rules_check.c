#include "rules.h"
#include "unity.h"

#include <math.h>

static nk_feedback_night nights[NK_FB_NIGHT_CAPACITY];
static nk_feedback_rule_input input;
static nk_feedback_rule_result result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_feedback_rule_input){.nights = nights, .target_sleep_min = 420};
    result = (nk_feedback_rule_result){0};
    for (int i = 0; i < NK_FB_NIGHT_CAPACITY; ++i) {
        nights[i] = (nk_feedback_night){.days_ago = i, .quality = NK_ANALYSIS_QUALITY_OK};
    }
}

void tearDown(void) {
}

static void expect(nk_feedback_rule rule, int matched) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_evaluate_rules(&input, &result));
    TEST_ASSERT_EQUAL_INT(matched, result.matched[rule]);
}

static void test_fb01_range_and_four_nights(void) {
    input.night_count = 4;
    const double clocks[] = {1380.0, 1470.0, 1410.0, -40.0};
    for (size_t i = 0; i < 4; ++i) {
        nights[i].onset_clock_min = (nk_optional_double){1, clocks[i]};
    }
    expect(NK_FB_RULE_01, 1);
    nights[1].onset_clock_min.value = 1469.9;
    expect(NK_FB_RULE_01, 0);
    nights[1].onset_clock_min.value = 1470.0;
    nights[3].onset_clock_min.has_value = 0;
    expect(NK_FB_RULE_01, 0);
}

static void test_fb02_weekday_and_weekend_medians(void) {
    input.night_count = 3;
    for (size_t i = 0; i < 3; ++i) {
        nights[i].onset_clock_min = (nk_optional_double){1, i == 2 ? -1410.0 : 1410.0};
        nights[i].weekend = (nk_optional_int){1, i == 2};
    }
    expect(NK_FB_RULE_02, 1);
    nights[2].onset_clock_min.value = 1469.9;
    expect(NK_FB_RULE_02, 0);
    nights[2].onset_clock_min.value = 1470.0;
    nights[0].weekend.has_value = 0;
    expect(NK_FB_RULE_02, 0);
}

static void test_fb03_thirty_minutes_is_included(void) {
    input.night_count = 3;
    for (size_t i = 0; i < 3; ++i) {
        nights[i].tst_min = (nk_optional_double){1, 390.0};
    }
    expect(NK_FB_RULE_03, 1);
    nights[2].tst_min.value = 390.1;
    expect(NK_FB_RULE_03, 0);
    nights[2].tst_min.value = 390.0;
    nights[2].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    expect(NK_FB_RULE_03, 0);
}

static void test_fb04_more_than_thirty_minutes(void) {
    input.night_count = 3;
    for (size_t i = 0; i < 3; ++i) {
        nights[i].sol_min = (nk_optional_double){1, 30.1};
    }
    expect(NK_FB_RULE_04, 1);
    nights[2].sol_min.value = 30.0;
    expect(NK_FB_RULE_04, 0);
}

static void test_fb05_two_nights_per_group_and_five_minutes(void) {
    input.night_count = 4;
    for (size_t i = 0; i < 4; ++i) {
        nights[i].sound = (nk_optional_int){1, i < 2};
        nights[i].sol_min = (nk_optional_double){1, i < 2 ? 20.0 : 25.0};
    }
    expect(NK_FB_RULE_05, 1);
    nights[3].sol_min.value = 24.9;
    expect(NK_FB_RULE_05, 0);
    nights[3].sol_min.value = 25.0;
    nights[0].sound.has_value = 0;
    expect(NK_FB_RULE_05, 0);
}

static void test_fb06_two_noise_awakenings_on_two_nights(void) {
    input.night_count = 2;
    nights[0].noise_awakenings = (nk_optional_int){1, 2};
    nights[1].noise_awakenings = (nk_optional_int){1, 2};
    expect(NK_FB_RULE_06, 1);
    nights[1].noise_awakenings.value = 1;
    expect(NK_FB_RULE_06, 0);
}

static void test_fb07_early_wake_and_light_rise(void) {
    input.night_count = 2;
    for (size_t i = 0; i < 2; ++i) {
        nights[i].wake_early_min = (nk_optional_double){1, 30.0};
        nights[i].light_rise_lx = (nk_optional_double){1, 10.0};
    }
    expect(NK_FB_RULE_07, 1);
    nights[1].wake_early_min.value = 29.9;
    expect(NK_FB_RULE_07, 0);
    nights[1].wake_early_min.value = 30.0;
    nights[1].light_rise_lx.value = 9.9;
    expect(NK_FB_RULE_07, 0);
    nights[1].light_rise_lx = (nk_optional_double){0, 10.0};
    expect(NK_FB_RULE_07, 0);
}

static void test_fb08_snoozes_and_curtain_settings(void) {
    input.night_count = 3;
    input.curtain_connected = (nk_optional_int){1, 1};
    input.curtain_before_alarm = (nk_optional_int){1, 0};
    for (size_t i = 0; i < 3; ++i) {
        nights[i].snoozes = (nk_optional_int){1, 2};
    }
    expect(NK_FB_RULE_08, 1);
    input.curtain_before_alarm.value = 1;
    expect(NK_FB_RULE_08, 0);
    input.curtain_before_alarm = (nk_optional_int){0, 0};
    expect(NK_FB_RULE_08, 0);
    input.curtain_before_alarm = (nk_optional_int){1, 0};
    nights[2].snoozes.value = 1;
    expect(NK_FB_RULE_08, 0);
}

static void test_fb09_disconnected_and_three_ok_nights(void) {
    input.night_count = 3;
    input.curtain_connected = (nk_optional_int){1, 0};
    expect(NK_FB_RULE_09, 1);
    input.curtain_connected.has_value = 0;
    expect(NK_FB_RULE_09, 0);
    input.curtain_connected = (nk_optional_int){1, 0};
    nights[2].quality = NK_ANALYSIS_QUALITY_FAILED;
    expect(NK_FB_RULE_09, 0);
}

static void test_fb10_thirty_snore_minutes_on_three_nights(void) {
    input.night_count = 3;
    for (size_t i = 0; i < 3; ++i) {
        nights[i].snore_min = (nk_optional_double){1, 30.0};
    }
    expect(NK_FB_RULE_10, 1);
    nights[2].snore_min.value = 29.9;
    expect(NK_FB_RULE_10, 0);
    nights[2].snore_min = (nk_optional_double){0, 30.0};
    expect(NK_FB_RULE_10, 0);
}

static void test_fb11_score_regular_and_target_variants(void) {
    input.night_count = 14;
    for (size_t i = 0; i < 14; ++i) {
        nights[i].score = (nk_optional_int){1, i < 7 ? 75 : 70};
    }
    expect(NK_FB_RULE_11, 1);
    TEST_ASSERT_EQUAL_INT(NK_FB_VARIANT_SCORE_UP, result.fb11_variant);
    for (size_t i = 0; i < 7; ++i) {
        nights[i].score.value = 74;
    }
    expect(NK_FB_RULE_11, 0);

    nights[0].onset_clock_min = (nk_optional_double){1, 1430.0};
    nights[1].onset_clock_min = (nk_optional_double){1, 10.0};
    nights[2].onset_clock_min = (nk_optional_double){1, 20.0};
    expect(NK_FB_RULE_11, 1);
    TEST_ASSERT_EQUAL_INT(NK_FB_VARIANT_REGULAR, result.fb11_variant);
    nights[2].onset_clock_min.value = 50.0;
    expect(NK_FB_RULE_11, 0);

    for (size_t i = 0; i < 4; ++i) {
        nights[i].tst_min = (nk_optional_double){1, 420.0};
    }
    expect(NK_FB_RULE_11, 1);
    TEST_ASSERT_EQUAL_INT(NK_FB_VARIANT_TARGET, result.fb11_variant);
}

static void test_fb12_ten_nights_and_seventy_percent(void) {
    input.night_count = 10;
    for (size_t i = 0; i < 10; ++i) {
        nights[i].tst_min = (nk_optional_double){1, 420.0};
        nights[i].sol_min = (nk_optional_double){1, i < 7 ? 31.0 : 30.0};
    }
    expect(NK_FB_RULE_12, 1);
    nights[6].sol_min.value = 30.0;
    expect(NK_FB_RULE_12, 0);
    nights[6].tst_min.value = 359.9;
    expect(NK_FB_RULE_12, 1);
    nights[6].tst_min.value = 360.0;
    expect(NK_FB_RULE_12, 0);
    nights[6].sol_min.value = 31.0;
    input.night_count = 9;
    expect(NK_FB_RULE_12, 0);
}

static void test_fb13_last_five_recorded_nights(void) {
    input.night_count = 6;
    for (size_t i = 0; i < 6; ++i) {
        nights[i].days_ago = (int)i * 4;
    }
    nights[0].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    nights[0].reasons = NK_ANALYSIS_Q05;
    nights[4].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    nights[4].reasons = NK_ANALYSIS_Q07;
    expect(NK_FB_RULE_13, 1);
    nights[4].reasons = NK_ANALYSIS_Q06;
    nights[5].quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    nights[5].reasons = NK_ANALYSIS_Q07;
    expect(NK_FB_RULE_13, 0);
}

static void test_calendar_windows_empty_input_and_unknown_values(void) {
    input.night_count = 3;
    nights[0].days_ago = 0;
    nights[1].days_ago = 6;
    nights[2].days_ago = 7;
    for (size_t i = 0; i < 3; ++i) {
        nights[i].tst_min = (nk_optional_double){1, 390.0};
    }
    expect(NK_FB_RULE_03, 0);
    TEST_ASSERT_EQUAL_INT(2, result.ok_nights7);
    TEST_ASSERT_EQUAL_INT(3, result.ok_nights14);
    nights[2].days_ago = 14;
    expect(NK_FB_RULE_03, 0);
    TEST_ASSERT_EQUAL_INT(2, result.ok_nights14);

    input.nights = NULL;
    input.night_count = 0;
    expect(NK_FB_RULE_01, 0);
    for (int i = 0; i <= NK_FB_RULE_COUNT; ++i) {
        TEST_ASSERT_FALSE(result.matched[i]);
    }
}

static void test_invalid_inputs_leave_output_unchanged(void) {
    input.night_count = 2;
    result.ok_nights7 = 123;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_evaluate_rules(NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_evaluate_rules(&input, NULL));
    input.target_sleep_min = 359;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_evaluate_rules(&input, &result));
    input.target_sleep_min = 420;
    input.night_count = 15;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_evaluate_rules(&input, &result));
    input.night_count = 2;
    nights[1].days_ago = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_evaluate_rules(&input, &result));
    nights[1].days_ago = 1;
    nights[1].tst_min = (nk_optional_double){1, NAN};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_evaluate_rules(&input, &result));
    nights[1].tst_min.has_value = 0;
    nights[1].sound = (nk_optional_int){1, 2};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_evaluate_rules(&input, &result));
    TEST_ASSERT_EQUAL_INT(123, result.ok_nights7);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fb01_range_and_four_nights);
    RUN_TEST(test_fb02_weekday_and_weekend_medians);
    RUN_TEST(test_fb03_thirty_minutes_is_included);
    RUN_TEST(test_fb04_more_than_thirty_minutes);
    RUN_TEST(test_fb05_two_nights_per_group_and_five_minutes);
    RUN_TEST(test_fb06_two_noise_awakenings_on_two_nights);
    RUN_TEST(test_fb07_early_wake_and_light_rise);
    RUN_TEST(test_fb08_snoozes_and_curtain_settings);
    RUN_TEST(test_fb09_disconnected_and_three_ok_nights);
    RUN_TEST(test_fb10_thirty_snore_minutes_on_three_nights);
    RUN_TEST(test_fb11_score_regular_and_target_variants);
    RUN_TEST(test_fb12_ten_nights_and_seventy_percent);
    RUN_TEST(test_fb13_last_five_recorded_nights);
    RUN_TEST(test_calendar_windows_empty_input_and_unknown_values);
    RUN_TEST(test_invalid_inputs_leave_output_unchanged);
    return UNITY_END();
}
