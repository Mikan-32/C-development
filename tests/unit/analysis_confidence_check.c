#include "confidence.h"
#include "unity.h"

#include <math.h>

static nk_epoch_record epochs[NK_ANALYSIS_STAGE_CAPACITY];
static nk_analysis_quality_input input;
static nk_analysis_stage_result stages;
static nk_analysis_confidence_context context;
static nk_analysis_confidence_result result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_analysis_quality_input){.mic_used = 1, .epochs = epochs};
    stages = (nk_analysis_stage_result){.onset_idx = -1, .final_sleep_idx = -1};
    context = (nk_analysis_confidence_context){1, 85};
    result = (nk_analysis_confidence_result){0};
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
                                      .breath_bpm = {1, 12.0},
                                      .breath_q = {1, 0.8}};
        stages.stages[i] = sleep ? NK_STAGE_LIGHT : NK_STAGE_WAKE;
    }

    refresh_quality();
    stages.stage_count = stages.quality.quality == NK_ANALYSIS_QUALITY_FAILED ? 0 : count;
    stages.onset_idx = sleep && stages.stage_count ? 0 : -1;
    stages.final_sleep_idx = sleep && stages.stage_count ? (int)count - 1 : -1;
}

static void evaluate(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));
}

static void test_high_confidence_and_stage_limit(void) {
    prepare(400, 1);
    evaluate();

    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_HIGH, result.confidence);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_MED, result.stage_confidence);
    TEST_ASSERT_TRUE(result.show_metrics);
    TEST_ASSERT_TRUE(result.show_stages);
    TEST_ASSERT_TRUE(result.show_stage_breakdown);
    TEST_ASSERT_TRUE(result.show_score);
    TEST_ASSERT_FALSE(result.score_reference_only);
}

static void test_ninety_percent_boundary(void) {
    prepare(600, 1);
    for (size_t i = 100; i < 160; ++i) {
        epochs[i].acc_cov = 0.0;
        stages.stages[i] = NK_STAGE_UNKNOWN;
    }
    refresh_quality();
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_HIGH, result.confidence);

    epochs[160].acc_cov = 0.0;
    stages.stages[160] = NK_STAGE_UNKNOWN;
    refresh_quality();
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_MED, result.confidence);
}

static void test_placement_and_offbed_prevent_high_confidence(void) {
    prepare(400, 1);
    context.placement_ok = 0;
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_MED, result.confidence);

    context.placement_ok = 1;
    epochs[0].flags = NK_EPF_OFFBED;
    refresh_quality();
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_MED, result.confidence);
    TEST_ASSERT_TRUE(result.show_score);
}

static void test_insufficient_quality_uses_reference_score(void) {
    prepare(120, 1);
    evaluate();

    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_LOW, result.confidence);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_LOW, result.stage_confidence);
    TEST_ASSERT_TRUE(result.show_metrics);
    TEST_ASSERT_TRUE(result.show_stages);
    TEST_ASSERT_FALSE(result.show_stage_breakdown);
    TEST_ASSERT_TRUE(result.show_score);
    TEST_ASSERT_TRUE(result.score_reference_only);
}

static void test_q07_hides_score_at_more_than_thirty_percent(void) {
    prepare(600, 1);
    for (size_t i = 0; i < 180; ++i) {
        epochs[i].flags = NK_EPF_OFFBED;
    }
    refresh_quality();
    evaluate();
    TEST_ASSERT_TRUE(result.show_score);

    epochs[180].flags = NK_EPF_OFFBED;
    refresh_quality();
    evaluate();
    TEST_ASSERT_FALSE(result.show_score);
    TEST_ASSERT_FALSE(result.score_reference_only);
    TEST_ASSERT_FALSE(result.show_stage_breakdown);
}

static void test_deep_sleep_thirty_five_percent_boundary(void) {
    prepare(400, 1);
    for (size_t i = 0; i < 140; ++i) {
        stages.stages[i] = NK_STAGE_DEEP;
    }
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_MED, result.stage_confidence);

    stages.stages[140] = NK_STAGE_DEEP;
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_LOW, result.stage_confidence);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_HIGH, result.confidence);
}

static void test_score_requires_seventy_points_and_defaults_are_conservative(void) {
    prepare(400, 1);
    context.usable_score_weight = 69;
    evaluate();
    TEST_ASSERT_FALSE(result.show_score);

    context.usable_score_weight = 70;
    evaluate();
    TEST_ASSERT_TRUE(result.show_score);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_evaluate_confidence(&input, &stages, NULL, &result));
    TEST_ASSERT_FALSE(result.show_score);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_MED, result.confidence);
}

static void test_snore_coverage_and_optional_microphone(void) {
    prepare(400, 1);
    for (size_t i = 0; i < 400; ++i) {
        epochs[i].mic_cov = i < 280 ? 0.8 : 0.0;
    }
    evaluate();
    TEST_ASSERT_TRUE(result.show_snore);

    epochs[279].mic_cov = 0.799;
    evaluate();
    TEST_ASSERT_FALSE(result.show_snore);

    input.mic_used = 0;
    refresh_quality();
    evaluate();
    TEST_ASSERT_FALSE(result.show_snore);
    TEST_ASSERT_TRUE(result.show_breath);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_HIGH, result.confidence);
}

static void test_breath_requires_half_of_sleep_epochs(void) {
    prepare(400, 1);
    for (size_t i = 0; i < 400; ++i) {
        epochs[i].breath_q = (nk_optional_double){i < 200, 0.6};
        epochs[i].breath_bpm = (nk_optional_double){i < 200, 12.0};
    }
    evaluate();
    TEST_ASSERT_TRUE(result.show_breath);

    epochs[199].breath_q.value = 0.599;
    evaluate();
    TEST_ASSERT_FALSE(result.show_breath);

    epochs[199].breath_q.value = 0.6;
    epochs[199].breath_bpm.has_value = 0;
    evaluate();
    TEST_ASSERT_FALSE(result.show_breath);
}

static void test_breath_denominator_excludes_wake(void) {
    prepare(400, 1);
    for (size_t i = 0; i < 400; ++i) {
        if (i >= 100 && i < 200) {
            stages.stages[i] = NK_STAGE_WAKE;
        }
        int good = i < 100 || (i >= 200 && i < 250);
        epochs[i].breath_q = (nk_optional_double){good, 0.6};
        epochs[i].breath_bpm = (nk_optional_double){good, 12.0};
    }
    evaluate();
    TEST_ASSERT_TRUE(result.show_breath);

    epochs[0].breath_q.value = 0.599;
    evaluate();
    TEST_ASSERT_FALSE(result.show_breath);
}

static void test_failed_quality_and_no_sleep_hide_results(void) {
    prepare(59, 1);
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_NONE, result.confidence);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_NONE, result.stage_confidence);
    TEST_ASSERT_FALSE(result.show_metrics);
    TEST_ASSERT_FALSE(result.show_stages);
    TEST_ASSERT_FALSE(result.show_score);
    TEST_ASSERT_FALSE(result.show_snore);
    TEST_ASSERT_FALSE(result.show_breath);

    prepare(400, 0);
    evaluate();
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_LOW, result.confidence);
    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_NONE, result.stage_confidence);
    TEST_ASSERT_TRUE(result.show_metrics);
    TEST_ASSERT_FALSE(result.show_stages);
    TEST_ASSERT_FALSE(result.show_score);
}

static void test_invalid_arguments(void) {
    prepare(400, 1);

    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_evaluate_confidence(NULL, &stages, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_evaluate_confidence(&input, NULL, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_evaluate_confidence(&input, &stages, NULL, NULL));

    context.placement_ok = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));

    context.placement_ok = 1;
    context.usable_score_weight = 101;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));
}

static void test_invalid_data_leaves_output_unchanged(void) {
    prepare(400, 1);
    result.confidence = NK_CONFIDENCE_LOW;
    result.show_stages = 123;

    epochs[399].mic_cov = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));

    epochs[399].mic_cov = 1.0;
    epochs[399].breath_q.value = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));

    epochs[399].breath_q.value = 0.8;
    epochs[399].breath_bpm.value = 0.0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));

    epochs[399].breath_bpm.value = 12.0;
    --stages.stage_count;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT,
                          nk_analysis_evaluate_confidence(&input, &stages, &context, &result));

    TEST_ASSERT_EQUAL_INT(NK_CONFIDENCE_LOW, result.confidence);
    TEST_ASSERT_EQUAL_INT(123, result.show_stages);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_high_confidence_and_stage_limit);
    RUN_TEST(test_ninety_percent_boundary);
    RUN_TEST(test_placement_and_offbed_prevent_high_confidence);
    RUN_TEST(test_insufficient_quality_uses_reference_score);
    RUN_TEST(test_q07_hides_score_at_more_than_thirty_percent);
    RUN_TEST(test_deep_sleep_thirty_five_percent_boundary);
    RUN_TEST(test_score_requires_seventy_points_and_defaults_are_conservative);
    RUN_TEST(test_snore_coverage_and_optional_microphone);
    RUN_TEST(test_breath_requires_half_of_sleep_epochs);
    RUN_TEST(test_breath_denominator_excludes_wake);
    RUN_TEST(test_failed_quality_and_no_sleep_hide_results);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_invalid_data_leaves_output_unchanged);
    return UNITY_END();
}
