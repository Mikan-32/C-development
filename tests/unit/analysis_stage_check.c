#include "stage.h"
#include "unity.h"

#include <math.h>

static nk_epoch_record epochs[NK_ANALYSIS_STAGE_CAPACITY];
static nk_analysis_quality_input input;
static nk_analysis_stage_config config;
static nk_analysis_stage_result result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    input = (nk_analysis_quality_input){.mic_used = 1, .epochs = epochs};
    config = nk_analysis_stage_default_config();
    result = (nk_analysis_stage_result){0};
}

void tearDown(void) {
}

static void prepare(size_t count, int movement) {
    input.epoch_count = count;
    input.end_ms = (int64_t)count * INT64_C(30000);
    for (size_t i = 0; i < count; ++i) {
        epochs[i] = (nk_epoch_record){.idx = (int)i, .acc_cov = 1.0, .move_n = {1, movement}};
    }
}

static void estimate(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_estimate_stages(&input, &config, &result));
}

static void assert_range(size_t start, size_t end, uint8_t expected) {
    for (size_t i = start; i < end; ++i) {
        TEST_ASSERT_EQUAL_UINT8(expected, result.stages[i]);
    }
}

static void test_defaults_and_quiet_sleep(void) {
    TEST_ASSERT_TRUE(config.wake_threshold == 2.5);
    TEST_ASSERT_EQUAL_UINT(20, config.onset_epochs);
    TEST_ASSERT_EQUAL_UINT(10, config.deep_half_window);
    TEST_ASSERT_EQUAL_UINT(6, config.deep_min_run);

    prepare(60, 0);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_estimate_stages(&input, NULL, &result));
    TEST_ASSERT_EQUAL_UINT(60, result.stage_count);
    TEST_ASSERT_EQUAL_INT(0, result.onset_idx);
    TEST_ASSERT_EQUAL_INT(59, result.final_sleep_idx);
    assert_range(0, 60, NK_STAGE_DEEP);
}

static void test_light_sleep_and_real_timestamps(void) {
    prepare(60, 2);
    input.start_ms = INT64_C(1794326400000);
    input.end_ms += input.start_ms;
    estimate();
    assert_range(0, 60, NK_STAGE_LIGHT);
}

static void test_awake_and_posture_weight(void) {
    prepare(60, 3);
    estimate();
    TEST_ASSERT_EQUAL_INT(-1, result.onset_idx);
    TEST_ASSERT_EQUAL_INT(-1, result.final_sleep_idx);
    assert_range(0, 60, NK_STAGE_WAKE);

    prepare(60, 0);
    for (size_t i = 0; i < 60; ++i) {
        epochs[i].posture = (nk_optional_int){1, 1};
    }
    estimate();
    assert_range(0, 60, NK_STAGE_WAKE);
}

static void test_missing_data_stays_unknown(void) {
    prepare(120, 2);
    epochs[30].acc_cov = 0.79;
    epochs[31].move_n.has_value = 0;
    estimate();
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_UNKNOWN, result.stages[30]);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_UNKNOWN, result.stages[31]);
}

static void test_two_sleep_epochs_between_wake_are_removed(void) {
    prepare(60, 6);
    epochs[30].move_n.value = 0;
    epochs[31].move_n.value = 0;
    estimate();
    assert_range(0, 60, NK_STAGE_WAKE);
}

static void test_three_sleep_epochs_are_retained(void) {
    prepare(60, 6);
    for (size_t i = 30; i < 33; ++i) {
        epochs[i].move_n.value = 0;
    }

    config.onset_epochs = 3;
    estimate();
    TEST_ASSERT_EQUAL_INT(30, result.onset_idx);
    TEST_ASSERT_EQUAL_INT(32, result.final_sleep_idx);
    assert_range(30, 33, NK_STAGE_LIGHT);
}

static void test_isolated_weak_wake_is_smoothed(void) {
    prepare(60, 2);
    epochs[26].move_n.value = 4;
    epochs[30].move_n.value = 3;
    estimate();
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_WAKE, result.stages[26]);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_LIGHT, result.stages[30]);

    epochs[30].move_n.value = 5;
    estimate();
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_WAKE, result.stages[30]);
}

static void test_unknown_keeps_its_weight_in_the_denominator(void) {
    prepare(120, 2);
    epochs[30].move_n.value = 4;
    epochs[31].acc_cov = 0.0;
    config.wake_threshold = 3.0;
    estimate();
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_LIGHT, result.stages[30]);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_UNKNOWN, result.stages[31]);
}

static void test_twenty_epoch_onset_boundary(void) {
    prepare(120, 2);
    for (size_t i = 19; i < 120; i += 20) {
        epochs[i].acc_cov = 0.0;
    }
    estimate();
    TEST_ASSERT_EQUAL_INT(-1, result.onset_idx);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_WAKE, result.stages[0]);

    epochs[19].acc_cov = 1.0;
    epochs[20].acc_cov = 0.0;
    estimate();
    TEST_ASSERT_EQUAL_INT(0, result.onset_idx);
    TEST_ASSERT_EQUAL_INT(118, result.final_sleep_idx);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_LIGHT, result.stages[19]);
}

static void test_sleep_before_onset_becomes_wake(void) {
    prepare(120, 2);
    epochs[10].acc_cov = 0.0;
    estimate();
    TEST_ASSERT_EQUAL_INT(11, result.onset_idx);
    assert_range(0, 10, NK_STAGE_WAKE);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_UNKNOWN, result.stages[10]);
}

static void test_six_candidate_deep_epochs_are_required(void) {
    prepare(60, 2);
    for (size_t i = 20; i < 45; ++i) {
        epochs[i].move_n.value = 0;
    }
    estimate();
    assert_range(0, 60, NK_STAGE_LIGHT);

    epochs[45].move_n.value = 0;
    estimate();
    assert_range(30, 36, NK_STAGE_DEEP);
}

static void test_breath_variation_and_sample_threshold(void) {
    prepare(60, 0);
    config.deep_half_window = 60;

    for (size_t i = 0; i < 5; ++i) {
        epochs[i].breath_q = (nk_optional_double){1, 0.6};
        epochs[i].breath_bpm = (nk_optional_double){1, i % 2 ? 11.0 : 9.0};
    }
    estimate();
    assert_range(0, 60, NK_STAGE_DEEP);

    epochs[5].breath_q = (nk_optional_double){1, 0.6};
    epochs[5].breath_bpm = (nk_optional_double){1, 11.0};
    estimate();
    assert_range(0, 60, NK_STAGE_LIGHT);

    epochs[5].breath_q.value = 0.599;
    estimate();
    assert_range(0, 60, NK_STAGE_DEEP);
}

static void test_equal_threshold_is_not_wake(void) {
    prepare(60, 0);
    config.wake_threshold = 0.0;
    estimate();
    assert_range(0, 60, NK_STAGE_DEEP);
}

static void test_failed_quality_has_no_stages(void) {
    prepare(59, 0);
    estimate();
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_FAILED, result.quality.quality);
    TEST_ASSERT_EQUAL_UINT(0, result.stage_count);
    TEST_ASSERT_EQUAL_INT(-1, result.onset_idx);

    prepare(60, 0);
    input.analysis_error = 1;
    estimate();
    TEST_ASSERT_EQUAL_UINT(0, result.stage_count);
    TEST_ASSERT_EQUAL_UINT(NK_ANALYSIS_Q11, result.quality.reasons);
}

static void test_invalid_config_and_arguments(void) {
    prepare(60, 0);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_estimate_stages(NULL, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_estimate_stages(&input, NULL, NULL));

    config.wake_threshold = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_estimate_stages(&input, &config, &result));

    config = nk_analysis_stage_default_config();
    config.onset_epochs = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_estimate_stages(&input, &config, &result));

    config = nk_analysis_stage_default_config();
    config.deep_half_window = NK_ANALYSIS_STAGE_CAPACITY + 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_estimate_stages(&input, &config, &result));

    config = nk_analysis_stage_default_config();
    config.deep_min_run = 0;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_estimate_stages(&input, &config, &result));
}

static void test_invalid_features_leave_output_unchanged(void) {
    prepare(60, 0);
    result.onset_idx = 123;
    result.stages[0] = NK_STAGE_WAKE;

    epochs[0].move_n.value = 31;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_estimate_stages(&input, NULL, &result));

    epochs[0].move_n.value = 0;
    epochs[0].posture = (nk_optional_int){1, 2};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_estimate_stages(&input, NULL, &result));

    epochs[0].posture.has_value = 0;
    epochs[0].breath_q = (nk_optional_double){1, NAN};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_estimate_stages(&input, NULL, &result));

    epochs[0].breath_q.has_value = 0;
    epochs[0].breath_bpm = (nk_optional_double){1, 0.0};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_estimate_stages(&input, NULL, &result));

    TEST_ASSERT_EQUAL_INT(123, result.onset_idx);
    TEST_ASSERT_EQUAL_UINT8(NK_STAGE_WAKE, result.stages[0]);
}

static void test_capacity_limit(void) {
    prepare(NK_ANALYSIS_STAGE_CAPACITY, 2);
    estimate();
    TEST_ASSERT_EQUAL_UINT(NK_ANALYSIS_STAGE_CAPACITY, result.stage_count);
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_STAGE_CAPACITY - 1, result.final_sleep_idx);

    ++input.epoch_count;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_estimate_stages(&input, NULL, &result));
}

/* UTCの0時。15分の倍数なので、区切りの位置は時刻の分だけで決まる。 */
#define NK_TEST_DAY_MS         INT64_C(1794268800000)
#define NK_TEST_CLOCK_MS(h, m) (NK_TEST_DAY_MS + ((int64_t)(h) * 60 + (m)) * INT64_C(60000))

static nk_analysis_stage_blocks blocks;

static void fill(size_t start, size_t end, uint8_t stage) {
    for (size_t i = start; i < end; ++i) {
        result.stages[i] = stage;
    }
    if (end > result.stage_count) {
        result.stage_count = end;
    }
}

static void make_blocks(int64_t start_ms, int tz_min) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_make_stage_blocks(&result, start_ms, tz_min, &blocks));
}

static void assert_block(size_t index, int start, int end, int stage) {
    TEST_ASSERT_TRUE(index < blocks.count);
    TEST_ASSERT_EQUAL_INT(start, blocks.blocks[index].start_idx);
    TEST_ASSERT_EQUAL_INT(end, blocks.blocks[index].end_idx);
    TEST_ASSERT_EQUAL_INT(stage, blocks.blocks[index].stage);
}

static void test_blocks_follow_local_quarter_hours(void) {
    fill(0, 16, NK_STAGE_WAKE);
    fill(16, 40, NK_STAGE_LIGHT);

    /* 23:30始まりなら、最初の区切りは30エポック（覚醒16・浅い14）。 */
    make_blocks(NK_TEST_CLOCK_MS(23, 30), 0);
    TEST_ASSERT_EQUAL_UINT(2, blocks.count);
    assert_block(0, 0, 30, NK_STAGE_WAKE);
    assert_block(1, 30, 40, NK_STAGE_LIGHT);

    /* 現地23:37始まりなら、最初の区切りは23:45までの16エポック。
     * UTCとの差を足して決める。最後の組は、UTCの余りとの和が負になる場合。 */
    const int64_t starts[] = {NK_TEST_CLOCK_MS(23, 37), NK_TEST_CLOCK_MS(23, 30),
                              NK_TEST_CLOCK_MS(14, 37), NK_TEST_CLOCK_MS(29, 7),
                              NK_TEST_CLOCK_MS(23, 45)};
    const int zones[] = {0, 7, 540, -330, -8};
    for (size_t i = 0; i < sizeof(zones) / sizeof(zones[0]); ++i) {
        make_blocks(starts[i], zones[i]);
        TEST_ASSERT_EQUAL_UINT(2, blocks.count);
        assert_block(0, 0, 16, NK_STAGE_WAKE);
        assert_block(1, 16, 40, NK_STAGE_LIGHT);
    }
}

static void test_blocks_unknown_majority_ties_and_merging(void) {
    fill(0, 15, NK_STAGE_UNKNOWN); /* 半分が不明なら「取得なし」 */
    fill(15, 30, NK_STAGE_LIGHT);
    fill(30, 44, NK_STAGE_UNKNOWN); /* 不明は半分未満。覚醒と深いが同数なら覚醒 */
    fill(44, 52, NK_STAGE_WAKE);
    fill(52, 60, NK_STAGE_DEEP);
    fill(60, 75, NK_STAGE_LIGHT); /* 浅いと深いが同数なら浅い */
    fill(75, 90, NK_STAGE_DEEP);
    fill(90, 100, NK_STAGE_LIGHT); /* 深いが続く区切りは1つにまとめる */
    fill(100, 150, NK_STAGE_DEEP);

    make_blocks(NK_TEST_CLOCK_MS(0, 0), 0);
    TEST_ASSERT_EQUAL_UINT(4, blocks.count);
    assert_block(0, 0, 30, NK_STAGE_UNKNOWN);
    assert_block(1, 30, 60, NK_STAGE_WAKE);
    assert_block(2, 60, 90, NK_STAGE_LIGHT);
    assert_block(3, 90, 150, NK_STAGE_DEEP);
}

static void test_blocks_merge_light_and_deep_when_insufficient(void) {
    fill(0, 10, NK_STAGE_LIGHT);
    fill(10, 30, NK_STAGE_DEEP);
    fill(30, 42, NK_STAGE_WAKE);
    fill(42, 51, NK_STAGE_LIGHT);
    fill(51, 60, NK_STAGE_DEEP);

    make_blocks(NK_TEST_CLOCK_MS(0, 0), 0);
    TEST_ASSERT_EQUAL_UINT(2, blocks.count);
    assert_block(0, 0, 30, NK_STAGE_DEEP);
    assert_block(1, 30, 60, NK_STAGE_WAKE);

    /* 眠り（浅い9＋深い9）が覚醒12より多い。「眠り」は浅いの値で返す。 */
    result.quality.quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
    make_blocks(NK_TEST_CLOCK_MS(0, 0), 0);
    TEST_ASSERT_EQUAL_UINT(1, blocks.count);
    assert_block(0, 0, 60, NK_STAGE_LIGHT);
}

static void test_blocks_capacity_and_invalid_input(void) {
    make_blocks(NK_TEST_CLOCK_MS(23, 30), 0);
    TEST_ASSERT_EQUAL_UINT(0, blocks.count);

    /* 23:44:30始まりは最初の区切りが1エポックで、区切りの数が最も多くなる。 */
    for (size_t i = 0; i < NK_ANALYSIS_STAGE_CAPACITY; ++i) {
        fill(i, i + 1, (i + 29) / 30 % 2 ? NK_STAGE_LIGHT : NK_STAGE_WAKE);
    }
    make_blocks(NK_TEST_CLOCK_MS(23, 44) + 30000, 0);
    TEST_ASSERT_EQUAL_UINT(57, blocks.count);
    TEST_ASSERT_TRUE(blocks.count <= NK_ANALYSIS_STAGE_BLOCK_CAPACITY);
    assert_block(0, 0, 1, NK_STAGE_WAKE);
    assert_block(56, 1651, NK_ANALYSIS_STAGE_CAPACITY, NK_STAGE_WAKE);

    blocks.count = 99;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_make_stage_blocks(NULL, 0, 0, &blocks));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_make_stage_blocks(&result, 0, 0, NULL));
    result.stage_count = NK_ANALYSIS_STAGE_CAPACITY + 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_analysis_make_stage_blocks(&result, 0, 0, &blocks));
    result.stage_count = NK_ANALYSIS_STAGE_CAPACITY;
    result.stages[5] = NK_STAGE_DEEP + 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_analysis_make_stage_blocks(&result, 0, 0, &blocks));
    TEST_ASSERT_EQUAL_UINT(99, blocks.count);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults_and_quiet_sleep);
    RUN_TEST(test_light_sleep_and_real_timestamps);
    RUN_TEST(test_awake_and_posture_weight);
    RUN_TEST(test_missing_data_stays_unknown);
    RUN_TEST(test_two_sleep_epochs_between_wake_are_removed);
    RUN_TEST(test_three_sleep_epochs_are_retained);
    RUN_TEST(test_isolated_weak_wake_is_smoothed);
    RUN_TEST(test_unknown_keeps_its_weight_in_the_denominator);
    RUN_TEST(test_twenty_epoch_onset_boundary);
    RUN_TEST(test_sleep_before_onset_becomes_wake);
    RUN_TEST(test_six_candidate_deep_epochs_are_required);
    RUN_TEST(test_breath_variation_and_sample_threshold);
    RUN_TEST(test_equal_threshold_is_not_wake);
    RUN_TEST(test_failed_quality_has_no_stages);
    RUN_TEST(test_invalid_config_and_arguments);
    RUN_TEST(test_invalid_features_leave_output_unchanged);
    RUN_TEST(test_capacity_limit);
    RUN_TEST(test_blocks_follow_local_quarter_hours);
    RUN_TEST(test_blocks_unknown_majority_ties_and_merging);
    RUN_TEST(test_blocks_merge_light_and_deep_when_insufficient);
    RUN_TEST(test_blocks_capacity_and_invalid_input);
    return UNITY_END();
}
