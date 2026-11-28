#include "selection.h"
#include "unity.h"

static nk_feedback_rule_result candidates;
static nk_feedback_selection_context context;
static nk_feedback_selection result;

void setUp(void);
void tearDown(void);

void setUp(void) {
    candidates = (nk_feedback_rule_result){.ok_nights7 = 3, .ok_nights14 = 3};
    context = (nk_feedback_selection_context){.recorded_nights = 14};
    result = (nk_feedback_selection){0};
}

void tearDown(void) {
}

static void select_items(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_select(&candidates, &context, &result));
}

static int listed(nk_feedback_rule rule) {
    for (size_t i = 0; i < result.list_count; ++i) {
        if (result.list[i].rule == rule) {
            return 1;
        }
    }
    return 0;
}

static void enable_positive(void) {
    candidates.matched[NK_FB_RULE_11] = 1;
    candidates.fb11_variant = NK_FB_VARIANT_REGULAR;
}

static void test_high_priority_and_first_display_bonus(void) {
    candidates.matched[NK_FB_RULE_01] = 1;
    candidates.matched[NK_FB_RULE_02] = 1;
    context.history[NK_FB_RULE_01].shown_days_ago = (nk_optional_int){1, 3};
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_01, result.home.rule);
    candidates.matched[NK_FB_RULE_03] = 1;
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, result.home.rule);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, result.list[0].rule);
}

static void test_equal_priority_bonus_and_rule_number_tie(void) {
    candidates.matched[NK_FB_RULE_02] = 1;
    candidates.matched[NK_FB_RULE_04] = 1;
    context.history[NK_FB_RULE_02].shown_days_ago = (nk_optional_int){1, 3};
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_04, result.home.rule);
    context.history[NK_FB_RULE_02].shown_days_ago.has_value = 0;
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_02, result.home.rule);
}

static void test_home_prefers_positive_without_high_priority(void) {
    candidates.matched[NK_FB_RULE_02] = 1;
    enable_positive();
    context.history[NK_FB_RULE_11].shown_days_ago = (nk_optional_int){1, 3};
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_11, result.home.rule);
    TEST_ASSERT_EQUAL_INT(NK_FB_VARIANT_REGULAR, result.home.variant);
    candidates.matched[NK_FB_RULE_03] = 1;
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, result.home.rule);
}

static void test_list_maximum_and_positive_slot(void) {
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        candidates.matched[rule] = 1;
    }
    enable_positive();
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_LIST_CAPACITY, result.list_count);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_01, result.list[0].rule);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, result.list[1].rule);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_02, result.list[2].rule);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_11, result.list[3].rule);
    for (size_t i = 0; i < result.list_count; ++i) {
        for (size_t j = i + 1; j < result.list_count; ++j) {
            TEST_ASSERT_TRUE(result.list[i].rule != result.list[j].rule);
        }
    }
}

static void test_fb12_is_last_and_never_home(void) {
    candidates.matched[NK_FB_RULE_12] = 1;
    candidates.matched[NK_FB_RULE_09] = 1;
    context.history[NK_FB_RULE_09].shown_days_ago = (nk_optional_int){1, 3};
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_09, result.home.rule);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_12, result.list[result.list_count - 1].rule);
    candidates.matched[NK_FB_RULE_09] = 0;
    context.history[NK_FB_RULE_09].closed_days_ago = (nk_optional_int){1, 0};
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_NONE, result.home.rule);
    TEST_ASSERT_EQUAL_INT(1, result.list_count);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_12, result.list[0].rule);
}

static void test_three_day_boundary(void) {
    candidates.matched[NK_FB_RULE_01] = 1;
    context.history[NK_FB_RULE_01].shown_days_ago = (nk_optional_int){1, 2};
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_01));
    context.history[NK_FB_RULE_01].shown_days_ago.value = 3;
    select_items();
    TEST_ASSERT_TRUE(listed(NK_FB_RULE_01));
}

static void test_changed_evidence_only_bypasses_normal_wait(void) {
    candidates.matched[NK_FB_RULE_01] = 1;
    context.history[NK_FB_RULE_01].shown_days_ago = (nk_optional_int){1, 0};
    context.evidence_changed[NK_FB_RULE_01] = 1;
    select_items();
    TEST_ASSERT_TRUE(listed(NK_FB_RULE_01));
    context.history[NK_FB_RULE_01].closed_days_ago = (nk_optional_int){1, 0};
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_01));
    context.history[NK_FB_RULE_01].closed_days_ago.value = 7;
    context.history[NK_FB_RULE_01].applied_days_ago = (nk_optional_int){1, 0};
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_01));
}

static void test_closed_seven_day_boundary(void) {
    candidates.matched[NK_FB_RULE_04] = 1;
    context.history[NK_FB_RULE_04].shown_days_ago = (nk_optional_int){1, 10};
    context.history[NK_FB_RULE_04].closed_days_ago = (nk_optional_int){1, 6};
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_04));
    context.history[NK_FB_RULE_04].closed_days_ago.value = 7;
    select_items();
    TEST_ASSERT_TRUE(listed(NK_FB_RULE_04));
}

static void test_applied_fourteen_day_boundary(void) {
    candidates.matched[NK_FB_RULE_08] = 1;
    context.history[NK_FB_RULE_08].shown_days_ago = (nk_optional_int){1, 20};
    context.history[NK_FB_RULE_08].applied_days_ago = (nk_optional_int){1, 13};
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_08));
    context.history[NK_FB_RULE_08].applied_days_ago.value = 14;
    select_items();
    TEST_ASSERT_TRUE(listed(NK_FB_RULE_08));
}

static void test_fb12_thirty_days_even_when_evidence_changes(void) {
    candidates.matched[NK_FB_RULE_12] = 1;
    context.history[NK_FB_RULE_12].shown_days_ago = (nk_optional_int){1, 29};
    context.evidence_changed[NK_FB_RULE_12] = 1;
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_12));
    context.history[NK_FB_RULE_12].shown_days_ago.value = 30;
    select_items();
    TEST_ASSERT_TRUE(listed(NK_FB_RULE_12));
}

static void test_empty_candidates_wait_or_use_generic_fallback(void) {
    candidates = (nk_feedback_rule_result){0};
    for (int nights = 0; nights < 3; ++nights) {
        context.recorded_nights = nights;
        select_items();
        TEST_ASSERT_EQUAL_INT(3 - nights, result.nights_until_advice);
        TEST_ASSERT_EQUAL_INT(0, result.list_count);
        TEST_ASSERT_EQUAL_INT(NK_FB_RULE_NONE, result.home.rule);
    }
    context.recorded_nights = 3;
    select_items();
    TEST_ASSERT_EQUAL_INT(0, result.nights_until_advice);
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_09, result.home.rule);
    TEST_ASSERT_TRUE(result.home.is_fallback);
    TEST_ASSERT_EQUAL_INT(1, result.list_count);
}

static void test_fallback_respects_wait_and_two_night_fb13_can_appear(void) {
    context.history[NK_FB_RULE_09].shown_days_ago = (nk_optional_int){1, 1};
    select_items();
    TEST_ASSERT_EQUAL_INT(0, result.list_count);
    TEST_ASSERT_EQUAL_INT(0, result.nights_until_advice);
    candidates = (nk_feedback_rule_result){0};
    context.recorded_nights = 2;
    candidates.matched[NK_FB_RULE_13] = 1;
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_13, result.home.rule);
    TEST_ASSERT_EQUAL_INT(0, result.nights_until_advice);
}

static void test_fb11_variants_share_display_history(void) {
    enable_positive();
    context.history[NK_FB_RULE_11].shown_days_ago = (nk_optional_int){1, 2};
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_11));
    candidates.fb11_variant = NK_FB_VARIANT_SCORE_UP;
    select_items();
    TEST_ASSERT_FALSE(listed(NK_FB_RULE_11));
}

static void test_rule_evaluation_connects_to_selection(void) {
    nk_feedback_night nights[4] = {0};
    const double onsets[] = {1380.0, 1470.0, 1390.0, 1450.0};
    for (int i = 0; i < 4; ++i) {
        nights[i] = (nk_feedback_night){.days_ago = i,
                                        .quality = NK_ANALYSIS_QUALITY_OK,
                                        .onset_clock_min = {1, onsets[i]},
                                        .tst_min = {1, 390.0},
                                        .sol_min = {1, 45.0}};
    }
    nk_feedback_rule_input input = {.nights = nights, .night_count = 4, .target_sleep_min = 420};
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_feedback_evaluate_rules(&input, &candidates));
    context.recorded_nights = 4;
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_01, result.home.rule);
    context.history[NK_FB_RULE_01].shown_days_ago = (nk_optional_int){1, 0};
    select_items();
    TEST_ASSERT_EQUAL_INT(NK_FB_RULE_03, result.home.rule);
}

static void test_weekly_selection_respects_recorded_actions(void) {
    candidates.matched[NK_FB_RULE_01] = 1;
    candidates.matched[NK_FB_RULE_03] = 1;
    enable_positive();

    int displayed[NK_FB_RULE_COUNT + 1];
    for (int rule = 0; rule <= NK_FB_RULE_COUNT; ++rule) {
        displayed[rule] = -1;
    }
    int closed = -1;
    int applied = -1;
    const nk_feedback_rule expected[] = {NK_FB_RULE_01, NK_FB_RULE_03,   NK_FB_RULE_11,
                                         NK_FB_RULE_09, NK_FB_RULE_NONE, NK_FB_RULE_11,
                                         NK_FB_RULE_09};

    for (int day = 0; day < 7; ++day) {
        context = (nk_feedback_selection_context){.recorded_nights = 14};
        for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
            if (displayed[rule] >= 0) {
                context.history[rule].shown_days_ago = (nk_optional_int){1, day - displayed[rule]};
            }
        }
        if (closed >= 0) {
            context.history[NK_FB_RULE_01].closed_days_ago = (nk_optional_int){1, day - closed};
        }
        if (applied >= 0) {
            context.history[NK_FB_RULE_03].applied_days_ago = (nk_optional_int){1, day - applied};
        }

        select_items();
        TEST_ASSERT_EQUAL_INT(expected[day], result.home.rule);
        if (result.home.rule != NK_FB_RULE_NONE) {
            displayed[result.home.rule] = day;
        }
        if (result.home.rule == NK_FB_RULE_01) {
            closed = day;
        }
        if (result.home.rule == NK_FB_RULE_03) {
            applied = day;
        }
    }
}

static void test_invalid_input_leaves_output_unchanged(void) {
    result.nights_until_advice = 123;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_select(NULL, &context, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_select(&candidates, NULL, &result));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_select(&candidates, &context, NULL));
    context.history[NK_FB_RULE_01].shown_days_ago = (nk_optional_int){1, -1};
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_select(&candidates, &context, &result));
    context.history[NK_FB_RULE_01].shown_days_ago.has_value = 0;
    context.evidence_changed[NK_FB_RULE_01] = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_feedback_select(&candidates, &context, &result));
    context.evidence_changed[NK_FB_RULE_01] = 0;
    candidates.matched[NK_FB_RULE_01] = 2;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_select(&candidates, &context, &result));
    candidates.matched[NK_FB_RULE_01] = 0;
    candidates.matched[NK_FB_RULE_11] = 1;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_FORMAT, nk_feedback_select(&candidates, &context, &result));
    TEST_ASSERT_EQUAL_INT(123, result.nights_until_advice);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_high_priority_and_first_display_bonus);
    RUN_TEST(test_equal_priority_bonus_and_rule_number_tie);
    RUN_TEST(test_home_prefers_positive_without_high_priority);
    RUN_TEST(test_list_maximum_and_positive_slot);
    RUN_TEST(test_fb12_is_last_and_never_home);
    RUN_TEST(test_three_day_boundary);
    RUN_TEST(test_changed_evidence_only_bypasses_normal_wait);
    RUN_TEST(test_closed_seven_day_boundary);
    RUN_TEST(test_applied_fourteen_day_boundary);
    RUN_TEST(test_fb12_thirty_days_even_when_evidence_changes);
    RUN_TEST(test_empty_candidates_wait_or_use_generic_fallback);
    RUN_TEST(test_fallback_respects_wait_and_two_night_fb13_can_appear);
    RUN_TEST(test_fb11_variants_share_display_history);
    RUN_TEST(test_rule_evaluation_connects_to_selection);
    RUN_TEST(test_weekly_selection_respects_recorded_actions);
    RUN_TEST(test_invalid_input_leaves_output_unchanged);
    return UNITY_END();
}
