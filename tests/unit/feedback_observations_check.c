#include "observations.h"
#include "unity.h"

#include <math.h>
#include <string.h>

static nk_epoch_record epochs[400];
static nk_event_record events[16];
static nk_analysis_quality_input measurement;
static nk_analysis_stage_result stages;
static nk_feedback_observation_input input;
static nk_feedback_observation result;

void setUp(void);
void tearDown(void);

static void refresh(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_analysis_judge_quality(&measurement, &stages.quality));
}

void setUp(void) {
    int64_t start = INT64_C(8) * INT64_C(86400000) + INT64_C(22) * INT64_C(3600000);
    measurement = (nk_analysis_quality_input){.start_ms = start,
                                              .end_ms = start + INT64_C(12000000),
                                              .mic_used = 1,
                                              .epochs = epochs,
                                              .epoch_count = 400};
    stages =
        (nk_analysis_stage_result){.stage_count = 400, .onset_idx = 20, .final_sleep_idx = 399};

    for (int i = 0; i < 400; ++i) {
        epochs[i] = (nk_epoch_record){.session_id = 7,
                                      .idx = i,
                                      .acc_cov = 1.0,
                                      .mic_cov = 1.0,
                                      .move_n = {1, i < 20 ? 3 : 1}};
        stages.stages[i] = i < 20 ? NK_STAGE_WAKE : NK_STAGE_LIGHT;
    }
    input = (nk_feedback_observation_input){.measurement = &measurement,
                                            .stages = &stages,
                                            .events = events,
                                            .session_id = 7,
                                            .tz_min = 540,
                                            .light_used = 1,
                                            .noise_events_complete = 1,
                                            .sound_events_complete = 1,
                                            .alarm_events_complete = 1,
                                            .has_alarm_ms = 1,
                                            .alarm_ms = measurement.end_ms + INT64_C(1800000),
                                            .score = {1, 80}};
    result = (nk_feedback_observation){0};
    refresh();
}

void tearDown(void) {
}

static void observe(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_observe_night(&input, &result));
}

static void assert_value(nk_optional_double value, double expected) {
    TEST_ASSERT_TRUE(value.has_value);
    TEST_ASSERT_TRUE(fabs(value.value - expected) < 1.0e-8);
}

static void wake_run(int start, int count) {
    for (int i = start; i < start + count; ++i) {
        stages.stages[i] = NK_STAGE_WAKE;
    }
}

static void add_event(nk_event_type type, int64_t offset, nk_optional_double value) {
    events[input.event_count++] = (nk_event_record){.session_id = input.session_id,
                                                    .t_ms = measurement.start_ms + offset,
                                                    .type = type,
                                                    .value = value};
}

static void test_metrics_local_clock_and_weekend(void) {
    observe();
    assert_value(result.night.tst_min, 190.0);
    assert_value(result.night.sol_min, 10.0);
    assert_value(result.night.onset_clock_min, 430.0);
    assert_value(result.detail.bed_clock_min, 420.0);
    assert_value(result.detail.wake_clock_min, 620.0);
    assert_value(result.night.wake_early_min, 30.0);
    TEST_ASSERT_TRUE(result.night.weekend.value);

    input.tz_min = -540;
    observe();
    TEST_ASSERT_FALSE(result.night.weekend.value);

    input.has_alarm_ms = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.wake_early_min.has_value);
}

static void test_noise_two_minute_boundary(void) {
    wake_run(100, 4);
    add_event(NK_EVENT_NOISE, INT64_C(2880000), (nk_optional_double){0});
    observe();
    TEST_ASSERT_EQUAL_INT(1, result.night.noise_awakenings.value);

    --events[0].t_ms;
    observe();
    TEST_ASSERT_EQUAL_INT(0, result.night.noise_awakenings.value);

    events[0].t_ms = measurement.start_ms + INT64_C(3000000);
    observe();
    TEST_ASSERT_EQUAL_INT(1, result.night.noise_awakenings.value);

    ++events[0].t_ms;
    observe();
    TEST_ASSERT_EQUAL_INT(0, result.night.noise_awakenings.value);
}

static void test_noise_counts_awakenings_once(void) {
    wake_run(100, 4);
    wake_run(200, 4);
    add_event(NK_EVENT_NOISE, INT64_C(2910000), (nk_optional_double){0});
    add_event(NK_EVENT_NOISE, INT64_C(2990000), (nk_optional_double){0});
    add_event(NK_EVENT_NOISE, INT64_C(5990000), (nk_optional_double){0});
    observe();
    TEST_ASSERT_EQUAL_INT(2, result.night.noise_awakenings.value);
}

static void test_short_or_uncertain_wake_is_not_linked(void) {
    wake_run(100, 3);
    add_event(NK_EVENT_NOISE, INT64_C(2990000), (nk_optional_double){0});
    observe();
    TEST_ASSERT_EQUAL_INT(0, result.night.noise_awakenings.value);

    wake_run(100, 4);
    epochs[99].acc_cov = 0.0;
    stages.stages[99] = NK_STAGE_UNKNOWN;
    refresh();
    observe();
    TEST_ASSERT_EQUAL_INT(0, result.night.noise_awakenings.value);
}

static void test_incomplete_or_disabled_noise_is_unknown(void) {
    input.noise_events_complete = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.noise_awakenings.has_value);

    input.noise_events_complete = 1;
    measurement.mic_used = 0;
    refresh();
    observe();
    TEST_ASSERT_FALSE(result.night.noise_awakenings.has_value);
}

static void test_sound_only_before_onset_and_id_lookup_is_separate(void) {
    add_event(NK_EVENT_SOUND_START, INT64_C(60000), (nk_optional_double){1, 2.0});
    add_event(NK_EVENT_SOUND_STOP, INT64_C(120000), (nk_optional_double){1, 2.0});
    add_event(NK_EVENT_SOUND_START, INT64_C(600001), (nk_optional_double){1, 9.0});
    observe();
    TEST_ASSERT_TRUE(result.night.sound.has_value);
    TEST_ASSERT_EQUAL_INT(1, result.night.sound.value);
    TEST_ASSERT_EQUAL_INT(2, result.sound_id.value);
    TEST_ASSERT_NULL(result.detail.sound_name);
}

static void test_sound_absence_is_distinct_from_unknown(void) {
    observe();
    TEST_ASSERT_TRUE(result.night.sound.has_value);
    TEST_ASSERT_EQUAL_INT(0, result.night.sound.value);

    input.sound_events_complete = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.sound.has_value);

    epochs[5].flags = NK_EPF_SOUND_ON;
    observe();
    TEST_ASSERT_TRUE(result.night.sound.has_value);
    TEST_ASSERT_EQUAL_INT(1, result.night.sound.value);
    TEST_ASSERT_FALSE(result.sound_id.has_value);
}

static void test_snooze_uses_maximum_not_sum(void) {
    const int counts[] = {0, 1, 2, 2};
    for (int i = 0; i < 4; ++i) {
        add_event(NK_EVENT_ALARM, INT64_C(9000000) + i * INT64_C(60000),
                  (nk_optional_double){1, counts[i]});
    }
    observe();
    TEST_ASSERT_TRUE(result.night.snoozes.has_value);
    TEST_ASSERT_EQUAL_INT(2, result.night.snoozes.value);

    events[3].value.has_value = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.snoozes.has_value);

    input.event_count = 0;
    input.alarm_events_complete = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.snoozes.has_value);
}

static void test_light_chronological_rise_inside_twenty_minutes(void) {
    epochs[358].lux = (nk_optional_double){1, 0.0};
    epochs[359].lux = (nk_optional_double){1, 2.0};
    epochs[379].lux = (nk_optional_double){1, 12.0};
    epochs[399].lux = (nk_optional_double){1, 15.0};
    observe();
    assert_value(result.night.light_rise_lx, 13.0);
    assert_value(result.detail.light_clock_min, 610.0);
}

static void test_decreasing_or_missing_light_is_not_a_rise(void) {
    epochs[359].lux = (nk_optional_double){1, 30.0};
    epochs[379].lux = (nk_optional_double){1, 20.0};
    epochs[399].lux = (nk_optional_double){1, 10.0};
    observe();
    assert_value(result.night.light_rise_lx, 0.0);
    TEST_ASSERT_FALSE(result.detail.light_clock_min.has_value);

    epochs[359].lux.has_value = 0;
    epochs[379].lux.has_value = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.light_rise_lx.has_value);

    input.light_used = 0;
    observe();
    TEST_ASSERT_FALSE(result.night.light_rise_lx.has_value);
}

static void test_light_after_final_wake_is_excluded(void) {
    wake_run(380, 20);
    stages.final_sleep_idx = 379;
    epochs[359].lux = (nk_optional_double){1, 2.0};
    epochs[360].lux = (nk_optional_double){1, 3.0};
    epochs[399].lux = (nk_optional_double){1, 100.0};
    observe();
    assert_value(result.night.light_rise_lx, 1.0);
    TEST_ASSERT_FALSE(result.detail.light_clock_min.has_value);
}

static void test_partial_epoch_uses_actual_end(void) {
    measurement.end_ms -= INT64_C(20000);
    epochs[359].lux = (nk_optional_double){1, 2.0};
    epochs[399].lux = (nk_optional_double){1, 12.0};
    refresh();
    observe();
    assert_value(result.night.light_rise_lx, 10.0);
    assert_value(result.detail.light_clock_min, result.detail.wake_clock_min.value);
}

static void test_failed_quality_does_not_create_estimates(void) {
    measurement.epoch_count = 59;
    measurement.end_ms = measurement.start_ms + INT64_C(1770000);
    stages.stage_count = 0;
    stages.onset_idx = -1;
    stages.final_sleep_idx = -1;
    refresh();
    observe();
    TEST_ASSERT_EQUAL_INT(NK_ANALYSIS_QUALITY_FAILED, result.night.quality);
    TEST_ASSERT_FALSE(result.night.score.has_value);
    TEST_ASSERT_FALSE(result.night.onset_clock_min.has_value);
    TEST_ASSERT_FALSE(result.night.sound.has_value);
    TEST_ASSERT_FALSE(result.night.light_rise_lx.has_value);
}

static void test_observations_connect_to_feedback(void) {
    nk_feedback_night nights[3];
    nk_feedback_advice_context context = {0};
    int64_t base = measurement.start_ms;
    wake_run(100, 4);
    wake_run(200, 4);

    for (int day = 0; day < 3; ++day) {
        measurement.start_ms = base - day * INT64_C(86400000);
        measurement.end_ms = measurement.start_ms + INT64_C(12000000);
        input.days_ago = day;
        input.alarm_ms = measurement.end_ms + INT64_C(1800000);
        input.event_count = 0;
        if (day < 2) {
            add_event(NK_EVENT_NOISE, INT64_C(2990000), (nk_optional_double){0});
            add_event(NK_EVENT_NOISE, INT64_C(5990000), (nk_optional_double){0});
        }
        observe();
        nights[day] = result.night;
        context.nights[day] = result.detail;
    }

    nk_feedback_rule_input rule_input = {
        .nights = nights, .night_count = 3, .target_sleep_min = 420};
    nk_feedback_choice choice = {NK_FB_RULE_06, NK_FB_VARIANT_DEFAULT, 0};
    nk_feedback_advice advice;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_build_advice(&rule_input, &choice, &context, &advice));
    TEST_ASSERT_NOT_NULL(strstr(advice.message.body, "2 夜"));
}

static void test_invalid_events_leave_output_unchanged(void) {
    result.night.days_ago = 123;
    add_event(NK_EVENT_ALARM, INT64_C(60000), (nk_optional_double){1, 1.5});
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_observe_night(&input, &result));

    events[0].value.value = 1.0;
    events[0].session_id = 8;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_observe_night(&input, &result));

    events[0].session_id = 7;
    add_event(NK_EVENT_USER, INT64_C(30000), (nk_optional_double){0});
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_observe_night(&input, &result));

    input.event_count = 0;
    epochs[0].session_id = 8;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_observe_night(&input, &result));
    TEST_ASSERT_EQUAL_INT(123, result.night.days_ago);
}

static void test_invalid_arguments(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_observe_night(NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_observe_night(&input, NULL));

    input.noise_events_complete = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_observe_night(&input, &result));

    input.noise_events_complete = 1;
    input.tz_min = 841;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_observe_night(&input, &result));

    input.tz_min = 540;
    input.events = NULL;
    input.event_count = 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_observe_night(&input, &result));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_metrics_local_clock_and_weekend);
    RUN_TEST(test_noise_two_minute_boundary);
    RUN_TEST(test_noise_counts_awakenings_once);
    RUN_TEST(test_short_or_uncertain_wake_is_not_linked);
    RUN_TEST(test_incomplete_or_disabled_noise_is_unknown);
    RUN_TEST(test_sound_only_before_onset_and_id_lookup_is_separate);
    RUN_TEST(test_sound_absence_is_distinct_from_unknown);
    RUN_TEST(test_snooze_uses_maximum_not_sum);
    RUN_TEST(test_light_chronological_rise_inside_twenty_minutes);
    RUN_TEST(test_decreasing_or_missing_light_is_not_a_rise);
    RUN_TEST(test_light_after_final_wake_is_excluded);
    RUN_TEST(test_partial_epoch_uses_actual_end);
    RUN_TEST(test_failed_quality_does_not_create_estimates);
    RUN_TEST(test_observations_connect_to_feedback);
    RUN_TEST(test_invalid_events_leave_output_unchanged);
    RUN_TEST(test_invalid_arguments);
    return UNITY_END();
}
