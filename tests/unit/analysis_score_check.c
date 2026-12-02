#include "score.h"
#include "unity.h"

#include <math.h>

static nk_analysis_quality_result quality;
static nk_analysis_metrics metrics;
static nk_analysis_score_context context;
static nk_analysis_score_result result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    quality = (nk_analysis_quality_result){.quality = NK_ANALYSIS_QUALITY_OK};
    metrics = (nk_analysis_metrics){
        .tst_min = {1, 420.0}, .sol_min = {1, 15.0}, .waso_min = {1, 20.0}, .se = {1, 0.85}};
    context = nk_analysis_score_default_context();
    result = (nk_analysis_score_result){0};
}

void tearDown(void) {
}

static void calculate(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
}

static void assert_part(nk_analysis_score_part part, double expected) {
    TEST_ASSERT_TRUE(result.parts[part].has_value);
    TEST_ASSERT_TRUE(fabs(result.parts[part].value - expected) < 1.0e-8);
}

static void history(size_t day, nk_analysis_quality state, double clock) {
    context.history[day] = (nk_analysis_score_history_night){state, {1, clock}};
}

static void test_default_perfect_score_without_history(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_calculate_score(&quality, &metrics, NULL, &result));
    TEST_ASSERT_TRUE(result.score.has_value);
    TEST_ASSERT_EQUAL_INT(100, result.score.value);
    TEST_ASSERT_EQUAL_INT(85, result.usable_weight);
    TEST_ASSERT_EQUAL_INT(NK_SCORE_LABEL_VERY_GOOD, result.label);
    assert_part(NK_SCORE_PART_DURATION, 30.0);
    assert_part(NK_SCORE_PART_LATENCY, 15.0);
    assert_part(NK_SCORE_PART_CONTINUITY, 25.0);
    assert_part(NK_SCORE_PART_EFFICIENCY, 15.0);
    TEST_ASSERT_FALSE(result.parts[NK_SCORE_PART_REGULARITY].has_value);
}

static void test_specification_example(void) {
    metrics.tst_min.value = 390.0;
    metrics.sol_min.value = 25.0;
    metrics.waso_min.value = 30.0;
    metrics.se.value = 390.0 / 440.0;
    context.onset_clock_min = (nk_optional_double){1, 1435.0};
    for (size_t i = 0; i < 3; ++i) {
        history(i, NK_ANALYSIS_QUALITY_OK, 1395.0);
    }
    calculate();
    TEST_ASSERT_EQUAL_INT(88, result.score.value);
    TEST_ASSERT_EQUAL_INT(100, result.usable_weight);
    assert_part(NK_SCORE_PART_DURATION, 25.0);
    assert_part(NK_SCORE_PART_LATENCY, 12.0);
    assert_part(NK_SCORE_PART_CONTINUITY, 22.5);
    assert_part(NK_SCORE_PART_EFFICIENCY, 15.0);
    assert_part(NK_SCORE_PART_REGULARITY, 13.75);
    TEST_ASSERT_TRUE(result.has_focus);
    TEST_ASSERT_EQUAL_INT(NK_SCORE_PART_LATENCY, result.focus);
}

static void test_duration_clamps_to_zero_and_full_points(void) {
    const double minutes[] = {239.0, 240.0, 330.0, 420.0, 600.0};
    const double points[] = {0.0, 0.0, 15.0, 30.0, 30.0};
    for (size_t i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        metrics.tst_min.value = minutes[i];
        calculate();
        assert_part(NK_SCORE_PART_DURATION, points[i]);
    }
    context.target_sleep_min = 360;
    metrics.tst_min.value = 360;
    calculate();
    assert_part(NK_SCORE_PART_DURATION, 30.0);
    context.target_sleep_min = 540;
    calculate();
    assert_part(NK_SCORE_PART_DURATION, 0.0);
}

static void test_latency_boundaries(void) {
    const double minutes[] = {0.0, 15.0, 15.001, 30.0, 30.001, 45.0, 45.001, 60.0, 60.001};
    const double points[] = {15.0, 15.0, 12.0, 12.0, 8.25, 8.25, 4.5, 4.5, 1.5};
    for (size_t i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        metrics.sol_min.value = minutes[i];
        calculate();
        assert_part(NK_SCORE_PART_LATENCY, points[i]);
    }
}

static void test_continuity_and_efficiency_boundaries(void) {
    const double minutes[] = {0.0, 20.0, 70.0, 120.0, 200.0};
    const double points[] = {25.0, 25.0, 12.5, 0.0, 0.0};
    for (size_t i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        metrics.waso_min.value = minutes[i];
        calculate();
        assert_part(NK_SCORE_PART_CONTINUITY, points[i]);
    }
    const double efficiency[] = {0.0, 0.60, 0.725, 0.85, 1.0};
    const double efficiency_points[] = {0.0, 0.0, 7.5, 15.0, 15.0};
    for (size_t i = 0; i < sizeof(efficiency) / sizeof(efficiency[0]); ++i) {
        metrics.se.value = efficiency[i];
        calculate();
        assert_part(NK_SCORE_PART_EFFICIENCY, efficiency_points[i]);
    }
}

static void test_missing_parts_are_excluded_and_seventy_points_are_required(void) {
    metrics.waso_min.has_value = 0;
    calculate();
    TEST_ASSERT_EQUAL_INT(60, result.usable_weight);
    TEST_ASSERT_FALSE(result.score.has_value);
    for (size_t i = 0; i < NK_SCORE_PART_COUNT; ++i) {
        TEST_ASSERT_FALSE(result.parts[i].has_value);
    }
    metrics.sol_min.has_value = 0;
    metrics.waso_min.has_value = 1;
    calculate();
    TEST_ASSERT_EQUAL_INT(70, result.usable_weight);
    TEST_ASSERT_EQUAL_INT(100, result.score.value);
    TEST_ASSERT_FALSE(result.parts[NK_SCORE_PART_LATENCY].has_value);
}

static void test_regularity_requires_three_ok_nights(void) {
    context.onset_clock_min = (nk_optional_double){1, 0.0};
    history(0, NK_ANALYSIS_QUALITY_OK, 0.0);
    history(1, NK_ANALYSIS_QUALITY_OK, 0.0);
    history(2, NK_ANALYSIS_QUALITY_INSUFFICIENT, 0.0);
    calculate();
    TEST_ASSERT_EQUAL_INT(85, result.usable_weight);
    history(2, NK_ANALYSIS_QUALITY_OK, 0.0);
    calculate();
    assert_part(NK_SCORE_PART_REGULARITY, 15.0);
    context.history[2].onset_clock_min.has_value = 0;
    history(6, NK_ANALYSIS_QUALITY_OK, 0.0);
    calculate();
    TEST_ASSERT_EQUAL_INT(100, result.usable_weight);
    context.onset_clock_min.has_value = 0;
    calculate();
    TEST_ASSERT_EQUAL_INT(85, result.usable_weight);
}

static void test_midnight_and_even_median(void) {
    history(0, NK_ANALYSIS_QUALITY_OK, 1430.0);
    history(1, NK_ANALYSIS_QUALITY_OK, 10.0);
    history(2, NK_ANALYSIS_QUALITY_OK, 20.0);
    context.onset_clock_min = (nk_optional_double){1, 1450.0};
    calculate();
    assert_part(NK_SCORE_PART_REGULARITY, 15.0);
    context.onset_clock_min.value = 1415.0;
    calculate();
    assert_part(NK_SCORE_PART_REGULARITY, 14.38);
    TEST_ASSERT_EQUAL_INT(99, result.score.value);
    history(3, NK_ANALYSIS_QUALITY_OK, 40.0);
    context.onset_clock_min.value = 60.0;
    calculate();
    assert_part(NK_SCORE_PART_REGULARITY, 13.12);
    TEST_ASSERT_EQUAL_INT(98, result.score.value);
}

static void test_regularity_thirty_and_one_hundred_fifty_minutes(void) {
    for (size_t i = 0; i < 3; ++i) {
        history(i, NK_ANALYSIS_QUALITY_OK, 1000.0);
    }
    const double clocks[] = {1030.0, 1090.0, 1150.0, 850.0};
    const double points[] = {15.0, 7.5, 0.0, 0.0};
    context.onset_clock_min.has_value = 1;
    for (size_t i = 0; i < sizeof(clocks) / sizeof(clocks[0]); ++i) {
        context.onset_clock_min.value = clocks[i];
        calculate();
        assert_part(NK_SCORE_PART_REGULARITY, points[i]);
    }
}

static void test_quality_and_q07_control_score_visibility(void) {
    quality.quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    calculate();
    TEST_ASSERT_TRUE(result.score.has_value);
    TEST_ASSERT_TRUE(result.reference_only);
    TEST_ASSERT_EQUAL_INT(NK_SCORE_LABEL_REFERENCE, result.label);
    quality.reasons = NK_ANALYSIS_Q07;
    calculate();
    TEST_ASSERT_FALSE(result.score.has_value);
    TEST_ASSERT_FALSE(result.reference_only);
    TEST_ASSERT_EQUAL_INT(NK_SCORE_LABEL_NONE, result.label);
    quality.quality = NK_ANALYSIS_QUALITY_FAILED;
    quality.reasons = 0;
    calculate();
    TEST_ASSERT_FALSE(result.score.has_value);
}

static void test_focus_is_lowest_rate_and_ties_follow_weight_order(void) {
    calculate();
    TEST_ASSERT_FALSE(result.has_focus);
    metrics.waso_min.value = 30.0; /* 連続性0.9：すべて0.9以上なら強調しない */
    calculate();
    TEST_ASSERT_FALSE(result.has_focus);
    metrics.waso_min.value = 40.0; /* 連続性0.8 */
    calculate();
    TEST_ASSERT_TRUE(result.has_focus);
    TEST_ASSERT_EQUAL_INT(NK_SCORE_PART_CONTINUITY, result.focus);
    metrics.sol_min.value = 25.0; /* 寝つき0.8：同じなら配点の大きい連続性 */
    calculate();
    TEST_ASSERT_EQUAL_INT(NK_SCORE_PART_CONTINUITY, result.focus);
    metrics.tst_min.value = 384.0; /* 睡眠時間0.8：同じなら睡眠時間が先 */
    calculate();
    TEST_ASSERT_EQUAL_INT(NK_SCORE_PART_DURATION, result.focus);
    metrics.sol_min.value = 40.0; /* 寝つき0.55 */
    calculate();
    TEST_ASSERT_EQUAL_INT(NK_SCORE_PART_LATENCY, result.focus);
}

static void test_focus_follows_score_visibility(void) {
    metrics.sol_min.value = 40.0;
    quality.quality = NK_ANALYSIS_QUALITY_INSUFFICIENT; /* 参考値のスコアでも強調する */
    calculate();
    TEST_ASSERT_TRUE(result.has_focus);
    TEST_ASSERT_EQUAL_INT(NK_SCORE_PART_LATENCY, result.focus);
    quality.reasons = NK_ANALYSIS_Q07;
    calculate();
    TEST_ASSERT_FALSE(result.has_focus);
    quality = (nk_analysis_quality_result){.quality = NK_ANALYSIS_QUALITY_OK};
    metrics.waso_min.has_value = 0; /* 使えた配点が70未満 */
    calculate();
    TEST_ASSERT_FALSE(result.score.has_value);
    TEST_ASSERT_FALSE(result.has_focus);
}

static void test_rounding_and_zero_score(void) {
    metrics.sol_min.has_value = 0;
    metrics.tst_min.value = 352.5;
    metrics.waso_min.value = 57.5;
    metrics.se.value = 0.75625;
    calculate();
    TEST_ASSERT_EQUAL_INT(62, result.score.value);
    assert_part(NK_SCORE_PART_CONTINUITY, 15.62);
    assert_part(NK_SCORE_PART_EFFICIENCY, 9.38);
    metrics.tst_min.value = 240.0;
    metrics.waso_min.value = 120.0;
    metrics.se.value = 0.60;
    calculate();
    TEST_ASSERT_TRUE(result.score.has_value);
    TEST_ASSERT_EQUAL_INT(0, result.score.value);
}

static void test_label_boundaries_and_excluded_fields(void) {
    metrics.sol_min.has_value = 0;
    const int scores[] = {0, 54, 55, 69, 70, 84, 85, 100};
    const nk_analysis_score_label labels[] = {NK_SCORE_LABEL_RECOVERY,  NK_SCORE_LABEL_RECOVERY,
                                              NK_SCORE_LABEL_FAIR,      NK_SCORE_LABEL_FAIR,
                                              NK_SCORE_LABEL_GOOD,      NK_SCORE_LABEL_GOOD,
                                              NK_SCORE_LABEL_VERY_GOOD, NK_SCORE_LABEL_VERY_GOOD};
    for (size_t i = 0; i < sizeof(scores) / sizeof(scores[0]); ++i) {
        double rate = scores[i] / 100.0;
        metrics.tst_min.value = 240.0 + 180.0 * rate;
        metrics.waso_min.value = 120.0 - 100.0 * rate;
        metrics.se.value = 0.60 + 0.25 * rate;
        metrics.deep_min = (nk_optional_double){1, 999.0};
        calculate();
        TEST_ASSERT_EQUAL_INT(scores[i], result.score.value);
        TEST_ASSERT_EQUAL_INT(labels[i], result.label);
    }
}

static void test_invalid_inputs_leave_output_unchanged(void) {
    result.score = (nk_optional_int){1, 123};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(NULL, &metrics, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(&quality, NULL, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(&quality, &metrics, NULL, NULL));
    context.target_sleep_min = 359;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
    context.target_sleep_min = 541;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
    context.target_sleep_min = 420;
    metrics.tst_min.value = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
    metrics.tst_min.value = 420.0;
    metrics.se.value = 1.1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
    metrics.se.value = 0.85;
    context.onset_clock_min = (nk_optional_double){1, NAN};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
    context.onset_clock_min.value = 0.0;
    history(0, NK_ANALYSIS_QUALITY_OK, NAN);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_score(&quality, &metrics, &context, &result));
    TEST_ASSERT_TRUE(result.score.has_value);
    TEST_ASSERT_EQUAL_INT(123, result.score.value);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_default_perfect_score_without_history);
    RUN_TEST(test_specification_example);
    RUN_TEST(test_duration_clamps_to_zero_and_full_points);
    RUN_TEST(test_latency_boundaries);
    RUN_TEST(test_continuity_and_efficiency_boundaries);
    RUN_TEST(test_missing_parts_are_excluded_and_seventy_points_are_required);
    RUN_TEST(test_regularity_requires_three_ok_nights);
    RUN_TEST(test_midnight_and_even_median);
    RUN_TEST(test_regularity_thirty_and_one_hundred_fifty_minutes);
    RUN_TEST(test_quality_and_q07_control_score_visibility);
    RUN_TEST(test_focus_is_lowest_rate_and_ties_follow_weight_order);
    RUN_TEST(test_focus_follows_score_visibility);
    RUN_TEST(test_rounding_and_zero_score);
    RUN_TEST(test_label_boundaries_and_excluded_fields);
    RUN_TEST(test_invalid_inputs_leave_output_unchanged);
    return UNITY_END();
}
