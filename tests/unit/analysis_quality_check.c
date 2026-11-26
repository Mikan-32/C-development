#include "quality.h"
#include "unity.h"

#include <math.h>

#define NK_TEST_MAX_EPOCHS 1680
#define NK_TEST_EPOCH_MS   INT64_C(30000)

static nk_epoch_record epochs[NK_TEST_MAX_EPOCHS];
static nk_analysis_quality_input input;
static nk_analysis_quality_result result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_analysis_quality_input){.mic_used = 1, .epochs = epochs};
    result = (nk_analysis_quality_result){0};
}

void tearDown(void) {
}

static void prepare(size_t count) {
    input.epoch_count = count;
    input.end_ms = (int64_t)count * NK_TEST_EPOCH_MS;
    for (size_t i = 0; i < count; ++i) {
        epochs[i] = (nk_epoch_record){.idx = (int)i, .acc_cov = 1.0};
    }
}

static void judge(nk_analysis_quality quality, unsigned int reasons) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&input, &result));
    TEST_ASSERT_EQUAL_INT(quality, result.quality);
    TEST_ASSERT_EQUAL_UINT(reasons, result.reasons);
}

static void test_thirty_minute_boundary(void) {
    prepare(60);
    --input.end_ms;
    judge(NK_ANALYSIS_QUALITY_FAILED, NK_ANALYSIS_Q03);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1799999), result.valid_ms);

    ++input.end_ms;
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT, NK_ANALYSIS_Q06);
    TEST_ASSERT_EQUAL_INT64(INT64_C(1800000), result.valid_ms);
}

static void test_three_hour_boundary(void) {
    prepare(360);
    --input.end_ms;
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT, NK_ANALYSIS_Q06);

    ++input.end_ms;
    judge(NK_ANALYSIS_QUALITY_OK, 0);
}

static void test_coverage_threshold_and_gap_run(void) {
    prepare(360);
    epochs[0].acc_cov = 0.8;
    judge(NK_ANALYSIS_QUALITY_OK, 0);

    epochs[0].acc_cov = 0.799;
    epochs[2].acc_cov = 0.0;
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT, NK_ANALYSIS_Q06);

    epochs[1].acc_cov = 0.0;
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT, NK_ANALYSIS_Q04 | NK_ANALYSIS_Q06);
}

static void test_seventy_percent_boundary(void) {
    prepare(600);
    for (size_t i = 0; i < 180; ++i) {
        epochs[i].acc_cov = 0.0;
    }
    judge(NK_ANALYSIS_QUALITY_OK, NK_ANALYSIS_Q04);

    epochs[180].acc_cov = 0.0;
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT, NK_ANALYSIS_Q04 | NK_ANALYSIS_Q05);
}

static void test_offbed_threshold_uses_only_valid_epochs(void) {
    prepare(600);
    for (size_t i = 0; i < 100; ++i) {
        epochs[i].acc_cov = 0.0;
        epochs[i].flags = NK_EPF_OFFBED;
    }
    for (size_t i = 100; i < 250; ++i) {
        epochs[i].flags = NK_EPF_OFFBED;
    }
    judge(NK_ANALYSIS_QUALITY_OK, NK_ANALYSIS_Q04);

    epochs[250].flags = NK_EPF_OFFBED;
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT, NK_ANALYSIS_Q04 | NK_ANALYSIS_Q07);
}

static void test_optional_microphone_and_battery_reasons(void) {
    prepare(360);
    input.mic_used = 0;
    judge(NK_ANALYSIS_QUALITY_OK, NK_ANALYSIS_Q01);

    input.mic_used = 1;
    input.end_reason = NK_SESSION_END_BATTERY_LOW;
    epochs[4].flags = NK_EPF_MIC_BUSY;
    judge(NK_ANALYSIS_QUALITY_OK, NK_ANALYSIS_Q08 | NK_ANALYSIS_Q09);
}

static void test_failure_reasons_and_empty_input(void) {
    prepare(0);
    input.epochs = NULL;
    judge(NK_ANALYSIS_QUALITY_FAILED, NK_ANALYSIS_Q03);

    input.acc_start_failed = 1;
    judge(NK_ANALYSIS_QUALITY_FAILED, NK_ANALYSIS_Q02);

    input.acc_start_failed = 0;
    input.analysis_error = 1;
    judge(NK_ANALYSIS_QUALITY_FAILED, NK_ANALYSIS_Q11);
}

static void test_multiple_reasons_and_bit_assignment(void) {
    prepare(600);
    input.mic_used = 0;
    for (size_t i = 0; i < 240; ++i) {
        epochs[i].acc_cov = 0.0;
    }
    for (size_t i = 240; i < 349; ++i) {
        epochs[i].flags = NK_EPF_OFFBED;
    }

    TEST_ASSERT_EQUAL_UINT(144, NK_ANALYSIS_Q04 | NK_ANALYSIS_Q07);
    judge(NK_ANALYSIS_QUALITY_INSUFFICIENT,
          NK_ANALYSIS_Q01 | NK_ANALYSIS_Q04 | NK_ANALYSIS_Q05 | NK_ANALYSIS_Q07);
}

static void test_invalid_arguments(void) {
    prepare(60);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_judge_quality(NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_judge_quality(&input, NULL));

    input.start_ms = -1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_judge_quality(&input, &result));

    input.start_ms = input.end_ms + 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_judge_quality(&input, &result));

    input.start_ms = 0;
    input.epochs = NULL;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_judge_quality(&input, &result));
}

static void test_invalid_records_leave_output_unchanged(void) {
    prepare(60);
    result = (nk_analysis_quality_result){NK_ANALYSIS_QUALITY_OK, 123, 456};
    const double invalid[] = {NAN, INFINITY, -0.1, 1.1};

    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        epochs[0].acc_cov = invalid[i];
        TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_judge_quality(&input, &result));
        TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_OK, result.quality);
        TEST_ASSERT_EQUAL_UINT(123, result.reasons);
        TEST_ASSERT_EQUAL_INT64(456, result.valid_ms);
    }

    epochs[0].acc_cov = 1.0;
    epochs[1].idx = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_judge_quality(&input, &result));

    epochs[1].idx = 1;
    --input.epoch_count;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_judge_quality(&input, &result));

    input.epoch_count = NK_TEST_MAX_EPOCHS + 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_judge_quality(&input, &result));
}

static void test_fourteen_hour_limit(void) {
    prepare(NK_TEST_MAX_EPOCHS);
    judge(NK_ANALYSIS_QUALITY_OK, 0);
    TEST_ASSERT_EQUAL_INT64(INT64_C(50400000), result.valid_ms);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_thirty_minute_boundary);
    RUN_TEST(test_three_hour_boundary);
    RUN_TEST(test_coverage_threshold_and_gap_run);
    RUN_TEST(test_seventy_percent_boundary);
    RUN_TEST(test_offbed_threshold_uses_only_valid_epochs);
    RUN_TEST(test_optional_microphone_and_battery_reasons);
    RUN_TEST(test_failure_reasons_and_empty_input);
    RUN_TEST(test_multiple_reasons_and_bit_assignment);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_invalid_records_leave_output_unchanged);
    RUN_TEST(test_fourteen_hour_limit);
    return UNITY_END();
}
