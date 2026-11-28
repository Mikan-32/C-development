#include "audio_metrics.h"
#include "unity.h"

#include <math.h>

static nk_epoch_record epochs[NK_ANALYSIS_STAGE_CAPACITY];
static nk_analysis_quality_input input;
static nk_analysis_stage_result stages;
static nk_analysis_audio_metrics result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_analysis_quality_input){.mic_used = 1, .epochs = epochs};
    stages = (nk_analysis_stage_result){.onset_idx = -1, .final_sleep_idx = -1};
    result = (nk_analysis_audio_metrics){0};
}

void tearDown(void) {
}

static void refresh_quality(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&input, &stages.quality));
}

static void prepare(size_t count, int sleep) {
    input.epoch_count = count;
    input.end_ms = (int64_t)count * INT64_C(30000);
    for (size_t i = 0; i < count; ++i) {
        epochs[i] = (nk_epoch_record){.idx = (int)i,
                                      .acc_cov = 1.0,
                                      .mic_cov = 1.0,
                                      .move_n = {1, sleep ? 2 : 3},
                                      .snore_s = {1, 3},
                                      .breath_bpm = {1, 12.0},
                                      .breath_q = {1, 0.8}};
        stages.stages[i] = sleep ? NK_STAGE_LIGHT : NK_STAGE_WAKE;
    }
    refresh_quality();
    stages.stage_count = stages.quality.quality == NK_ANALYSIS_QUALITY_FAILED ? 0 : count;
    stages.onset_idx = sleep && stages.stage_count ? 0 : -1;
    stages.final_sleep_idx = sleep && stages.stage_count ? (int)count - 1 : -1;
}

static void calculate(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_calculate_audio_metrics(&input, &stages, &result));
}

static void assert_value(nk_optional_double actual, double expected) {
    TEST_ASSERT_TRUE(actual.has_value);
    TEST_ASSERT_TRUE(fabs(actual.value - expected) < 1.0e-8);
}

static void test_totals_and_median(void) {
    prepare(400, 1);
    calculate();
    assert_value(result.snore_min, 20.0);
    assert_value(result.breath_bpm, 12.0);
}

static void test_snore_seventy_percent_boundary(void) {
    prepare(400, 1);
    for (size_t i = 0; i < 400; ++i) {
        epochs[i].mic_cov = i < 280 ? 0.8 : 0.0;
        epochs[i].snore_s.value = i < 280 ? 3 : 30;
    }
    calculate();
    assert_value(result.snore_min, 14.0);
    epochs[279].mic_cov = 0.799;
    calculate();
    TEST_ASSERT_FALSE(result.snore_min.has_value);
    TEST_ASSERT_TRUE(result.breath_bpm.has_value);
}

static void test_microphone_optional_and_zero_is_present(void) {
    prepare(120, 1);
    for (size_t i = 0; i < 120; ++i) {
        epochs[i].snore_s = (nk_optional_int){0, 0};
    }
    calculate();
    assert_value(result.snore_min, 0.0);
    input.mic_used = 0;
    refresh_quality();
    calculate();
    TEST_ASSERT_FALSE(result.snore_min.has_value);
    assert_value(result.breath_bpm, 12.0);
}

static void test_breath_half_coverage_and_odd_even_medians(void) {
    prepare(120, 1);
    for (size_t i = 0; i < 120; ++i) {
        epochs[i].breath_q = (nk_optional_double){i < 61, 0.6};
        epochs[i].breath_bpm = (nk_optional_double){1, i < 61 ? 70.0 - (double)i : 999.0};
    }
    calculate();
    assert_value(result.breath_bpm, 40.0);
    epochs[60].breath_q.has_value = 0;
    calculate();
    assert_value(result.breath_bpm, 40.5);
    epochs[59].breath_q.value = 0.599;
    calculate();
    TEST_ASSERT_FALSE(result.breath_bpm.has_value);
    epochs[59].breath_q.value = 0.6;
    epochs[59].breath_bpm.has_value = 0;
    calculate();
    TEST_ASSERT_FALSE(result.breath_bpm.has_value);
}

static void test_wake_and_unknown_are_excluded_from_breath(void) {
    prepare(120, 1);
    for (size_t i = 20; i < 40; ++i) {
        stages.stages[i] = NK_STAGE_WAKE;
        epochs[i].breath_bpm.value = 100.0;
    }
    for (size_t i = 40; i < 60; ++i) {
        stages.stages[i] = NK_STAGE_UNKNOWN;
        epochs[i].acc_cov = 0.0;
        epochs[i].breath_bpm.value = 100.0;
    }
    for (size_t i = 0; i < 120; ++i) {
        epochs[i].breath_q.has_value = i < 20 || (i >= 60 && i < 80);
    }
    stages.stages[0] = NK_STAGE_DEEP;
    refresh_quality();
    calculate();
    assert_value(result.breath_bpm, 12.0);
    epochs[0].breath_q.has_value = 0;
    calculate();
    TEST_ASSERT_FALSE(result.breath_bpm.has_value);
}

static void test_one_decimal_rounding(void) {
    prepare(120, 1);
    for (size_t i = 0; i < 120; ++i) {
        epochs[i].snore_s.value = 0;
        epochs[i].breath_bpm.value = 12.25;
    }
    epochs[0].snore_s.value = 9;
    calculate();
    assert_value(result.snore_min, 0.1);
    assert_value(result.breath_bpm, 12.2);
    epochs[0].snore_s.value = 3;
    for (size_t i = 0; i < 120; ++i) {
        epochs[i].breath_bpm.value = 12.35;
    }
    calculate();
    assert_value(result.snore_min, 0.1);
    assert_value(result.breath_bpm, 12.3);
}

static void test_failed_and_no_sleep_hide_results(void) {
    prepare(59, 1);
    calculate();
    TEST_ASSERT_FALSE(result.snore_min.has_value);
    TEST_ASSERT_FALSE(result.breath_bpm.has_value);
    prepare(400, 0);
    calculate();
    TEST_ASSERT_FALSE(result.snore_min.has_value);
    TEST_ASSERT_FALSE(result.breath_bpm.has_value);
}

static void test_partial_epoch_and_capacity(void) {
    prepare(121, 1);
    input.end_ms -= INT64_C(20000);
    epochs[120].snore_s.value = 10;
    refresh_quality();
    calculate();
    assert_value(result.snore_min, 6.2);
    prepare(NK_ANALYSIS_STAGE_CAPACITY, 1);
    calculate();
    assert_value(result.snore_min, 84.0);
    assert_value(result.breath_bpm, 12.0);
}

static void test_invalid_arguments(void) {
    prepare(120, 1);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_audio_metrics(NULL, &stages, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_audio_metrics(&input, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_audio_metrics(&input, &stages, NULL));
}

static void test_invalid_data_leaves_output_unchanged(void) {
    prepare(120, 1);
    result = (nk_analysis_audio_metrics){.snore_min = {1, 123.0}, .breath_bpm = {1, 456.0}};
    epochs[0].snore_s.value = -1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_audio_metrics(&input, &stages, &result));
    epochs[0].snore_s.value = 31;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_audio_metrics(&input, &stages, &result));
    epochs[0].snore_s.value = 3;
    epochs[119].breath_bpm.value = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_audio_metrics(&input, &stages, &result));
    epochs[119].breath_bpm.value = 12.0;
    epochs[119].mic_cov = 1.1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_audio_metrics(&input, &stages, &result));
    epochs[119].mic_cov = 1.0;
    --stages.stage_count;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_audio_metrics(&input, &stages, &result));
    assert_value(result.snore_min, 123.0);
    assert_value(result.breath_bpm, 456.0);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_totals_and_median);
    RUN_TEST(test_snore_seventy_percent_boundary);
    RUN_TEST(test_microphone_optional_and_zero_is_present);
    RUN_TEST(test_breath_half_coverage_and_odd_even_medians);
    RUN_TEST(test_wake_and_unknown_are_excluded_from_breath);
    RUN_TEST(test_one_decimal_rounding);
    RUN_TEST(test_failed_and_no_sleep_hide_results);
    RUN_TEST(test_partial_epoch_and_capacity);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_invalid_data_leaves_output_unchanged);
    return UNITY_END();
}
