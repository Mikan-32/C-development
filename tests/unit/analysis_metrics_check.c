#include "metrics.h"
#include "unity.h"

#include <math.h>

static nk_epoch_record epochs[NK_ANALYSIS_STAGE_CAPACITY];
static nk_analysis_quality_input input;
static nk_analysis_stage_result stages;
static nk_analysis_metrics metrics;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_analysis_quality_input){.mic_used = 1, .epochs = epochs};
    stages = (nk_analysis_stage_result){.onset_idx = -1, .final_sleep_idx = -1};
    metrics = (nk_analysis_metrics){0};
}

void tearDown(void) {
}

static void refresh_quality(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&input, &stages.quality));
    stages.stage_count =
        stages.quality.quality == NK_ANALYSIS_QUALITY_FAILED ? 0 : input.epoch_count;
}

static void prepare(size_t count) {
    input.epoch_count = count;
    input.end_ms = (int64_t)count * INT64_C(30000);
    for (size_t i = 0; i < count; ++i) {
        epochs[i] = (nk_epoch_record){.idx = (int)i, .acc_cov = 1.0, .move_n = {1, 2}};
        stages.stages[i] = NK_STAGE_WAKE;
    }
    refresh_quality();
}

static void interval(int first, int last) {
    stages.onset_idx = first;
    stages.final_sleep_idx = last;
    for (int i = first; i <= last; ++i) {
        stages.stages[i] = NK_STAGE_LIGHT;
    }
}

static void calculate(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_calculate_metrics(&input, &stages, &metrics));
}

static void assert_value(double expected, nk_optional_double actual) {
    TEST_ASSERT_TRUE(actual.has_value);
    TEST_ASSERT_TRUE(fabs(expected - actual.value) < 1.0e-8);
}

static void test_basic_metrics_and_absolute_times(void) {
    prepare(360);
    input.start_ms = INT64_C(1794326400000);
    input.end_ms += input.start_ms;
    interval(20, 299);

    for (int i = 50; i < 90; ++i) {
        stages.stages[i] = NK_STAGE_DEEP;
    }

    calculate();
    TEST_ASSERT_TRUE(fabs(metrics.valid_min - 180.0) < 1.0e-8);
    TEST_ASSERT_TRUE(fabs(metrics.tib_min - 180.0) < 1.0e-8);
    TEST_ASSERT_TRUE(fabs(metrics.unknown_min) < 1.0e-8);
    assert_value(140.0, metrics.tst_min);
    assert_value(10.0, metrics.sol_min);
    assert_value(0.0, metrics.waso_min);
    assert_value(20.0, metrics.deep_min);
    assert_value(120.0, metrics.light_min);
    assert_value(40.0, metrics.wake_min);
    assert_value(0.7778, metrics.se);
    TEST_ASSERT_TRUE(metrics.has_sleep_interval);
    TEST_ASSERT_EQUAL_INT64(input.start_ms + INT64_C(600000), metrics.onset_ms);
    TEST_ASSERT_EQUAL_INT64(input.start_ms + INT64_C(9000000), metrics.final_wake_ms);
}

static void test_awakening_requires_four_epochs(void) {
    prepare(360);
    interval(10, 349);

    for (int i = 50; i < 53; ++i) {
        stages.stages[i] = NK_STAGE_WAKE;
    }
    for (int i = 100; i < 104; ++i) {
        stages.stages[i] = NK_STAGE_WAKE;
    }

    calculate();
    assert_value(3.5, metrics.waso_min);
    assert_value(166.5, metrics.tst_min);
    assert_value(13.5, metrics.wake_min);
    TEST_ASSERT_TRUE(metrics.awakenings.has_value);
    TEST_ASSERT_EQUAL_INT(1, metrics.awakenings.value);

    for (int i = 100; i < 110; ++i) {
        stages.stages[i] = NK_STAGE_WAKE;
    }
    calculate();
    assert_value(6.5, metrics.waso_min);
    TEST_ASSERT_EQUAL_INT(1, metrics.awakenings.value);
}

static void test_efficiency_rounding_matches_reference(void) {
    prepare(64);
    interval(0, 33);
    calculate();
    assert_value(0.5312, metrics.se);

    prepare(160);
    interval(0, 20);
    calculate();
    assert_value(0.1313, metrics.se);

    prepare(160);
    interval(0, 22);
    calculate();
    assert_value(0.1437, metrics.se);
}

static void test_unknown_breaks_an_awakening_run(void) {
    prepare(360);
    interval(10, 349);

    for (int i = 100; i < 105; ++i) {
        stages.stages[i] = NK_STAGE_WAKE;
    }
    epochs[102].acc_cov = 0.0;
    stages.stages[102] = NK_STAGE_UNKNOWN;
    refresh_quality();

    calculate();
    assert_value(2.0, metrics.waso_min);
    TEST_ASSERT_EQUAL_INT(0, metrics.awakenings.value);
    TEST_ASSERT_TRUE(fabs(metrics.tib_min - 179.5) < 1.0e-8);
    TEST_ASSERT_TRUE(fabs(metrics.unknown_min - 0.5) < 1.0e-8);
}

static void test_partial_last_epoch_is_not_padded(void) {
    prepare(61);
    input.end_ms = INT64_C(1810000);
    interval(0, 60);
    refresh_quality();

    calculate();
    assert_value(30.0 + 1.0 / 6.0, metrics.tst_min);
    assert_value(1.0, metrics.se);
    TEST_ASSERT_EQUAL_INT64(input.end_ms, metrics.final_wake_ms);

    epochs[60].acc_cov = 0.0;
    stages.stages[60] = NK_STAGE_UNKNOWN;
    stages.final_sleep_idx = 59;
    refresh_quality();

    calculate();
    assert_value(30.0, metrics.tst_min);
    TEST_ASSERT_TRUE(fabs(metrics.unknown_min - 1.0 / 6.0) < 1.0e-8);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1800000), metrics.final_wake_ms);
}

static void test_no_onset_and_failed_quality_are_distinct(void) {
    prepare(60);
    calculate();
    assert_value(0.0, metrics.tst_min);
    TEST_ASSERT_FALSE(metrics.sol_min.has_value);
    TEST_ASSERT_FALSE(metrics.waso_min.has_value);
    TEST_ASSERT_FALSE(metrics.se.has_value);
    TEST_ASSERT_FALSE(metrics.awakenings.has_value);
    TEST_ASSERT_FALSE(metrics.has_sleep_interval);

    prepare(59);
    calculate();
    TEST_ASSERT_FALSE(metrics.tst_min.has_value);
    TEST_ASSERT_FALSE(metrics.has_sleep_interval);
    TEST_ASSERT_TRUE(fabs(metrics.valid_min - 29.5) < 1.0e-8);
}

static void test_unknown_movement_is_excluded_from_tib(void) {
    prepare(360);
    interval(20, 299);
    epochs[0].move_n.has_value = 0;
    stages.stages[0] = NK_STAGE_UNKNOWN;

    calculate();
    TEST_ASSERT_TRUE(fabs(metrics.valid_min - 180.0) < 1.0e-8);
    TEST_ASSERT_TRUE(fabs(metrics.tib_min - 179.5) < 1.0e-8);
    TEST_ASSERT_TRUE(fabs(metrics.unknown_min - 0.5) < 1.0e-8);
}

static void test_turns_ignore_missing_acceleration(void) {
    prepare(360);
    interval(20, 299);
    epochs[5].posture = (nk_optional_int){1, 1};
    epochs[6].posture = (nk_optional_int){1, 1};
    epochs[6].acc_cov = 0.0;
    stages.stages[6] = NK_STAGE_UNKNOWN;
    refresh_quality();

    calculate();
    TEST_ASSERT_TRUE(metrics.turns.has_value);
    TEST_ASSERT_EQUAL_INT(1, metrics.turns.value);
}

static void test_invalid_arguments(void) {
    prepare(60);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_calculate_metrics(NULL, &stages, &metrics));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_calculate_metrics(&input, NULL, &metrics));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_calculate_metrics(&input, &stages, NULL));
}

static void test_inconsistent_results_leave_output_unchanged(void) {
    prepare(60);
    metrics.tib_min = 123.0;

    ++stages.quality.valid_ms;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));
    --stages.quality.valid_ms;

    ++stages.stage_count;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));
    --stages.stage_count;

    stages.stages[0] = 99;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));

    stages.stages[0] = NK_STAGE_UNKNOWN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));

    stages.stages[0] = NK_STAGE_LIGHT;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));

    stages.stages[0] = NK_STAGE_WAKE;
    stages.onset_idx = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));

    stages.final_sleep_idx = 60;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_calculate_metrics(&input, &stages, &metrics));
    TEST_ASSERT_TRUE(fabs(metrics.tib_min - 123.0) < 1.0e-8);
}

static void test_connects_to_stage_estimation(void) {
    prepare(360);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_estimate_stages(&input, NULL, &stages));

    calculate();
    assert_value(180.0, metrics.tst_min);
    assert_value(0.0, metrics.sol_min);
    assert_value(1.0, metrics.se);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_basic_metrics_and_absolute_times);
    RUN_TEST(test_awakening_requires_four_epochs);
    RUN_TEST(test_efficiency_rounding_matches_reference);
    RUN_TEST(test_unknown_breaks_an_awakening_run);
    RUN_TEST(test_partial_last_epoch_is_not_padded);
    RUN_TEST(test_no_onset_and_failed_quality_are_distinct);
    RUN_TEST(test_unknown_movement_is_excluded_from_tib);
    RUN_TEST(test_turns_ignore_missing_acceleration);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_inconsistent_results_leave_output_unchanged);
    RUN_TEST(test_connects_to_stage_estimation);
    return UNITY_END();
}
