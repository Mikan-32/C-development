#include "templates.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

static void assert_allowed_text(const char *text) {
    static const char *forbidden[] = {"悪い", "ダメ", "だめ",       "失敗",   "睡眠不足", "すぎ",
                                      "異常", "危険", "病気",       "必ず",   "確実",     "原因",
                                      "せい", "べき", "しなければ", "不眠症", "無呼吸"};
    if (text == NULL) {
        return;
    }
    for (size_t i = 0; i < sizeof(forbidden) / sizeof(forbidden[0]); ++i) {
        TEST_ASSERT_NULL_MESSAGE(strstr(text, forbidden[i]), forbidden[i]);
    }
}

static void assert_template(const nk_feedback_template *item) {
    TEST_ASSERT_NOT_NULL(item);
    TEST_ASSERT_NOT_NULL(item->title);
    TEST_ASSERT_NOT_NULL(item->body);
    TEST_ASSERT_TRUE(item->title[0] != '\0');
    TEST_ASSERT_TRUE(item->body[0] != '\0');
    assert_allowed_text(item->title);
    assert_allowed_text(item->body);
    for (size_t i = 0; i < 3; ++i) {
        TEST_ASSERT_EQUAL_INT(item->evidence[i].name != NULL, item->evidence[i].value != NULL);
        assert_allowed_text(item->evidence[i].name);
        assert_allowed_text(item->evidence[i].value);
        assert_allowed_text(item->steps[i]);
    }
}

static void test_all_thirteen_rules_have_templates(void) {
    static const int priorities[NK_FB_RULE_COUNT] = {3, 2, 3, 2, 2, 2, 2, 2, 1, 1, 2, 1, 2};
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        nk_feedback_variant variant =
            rule == NK_FB_RULE_11 ? NK_FB_VARIANT_SCORE_UP : NK_FB_VARIANT_DEFAULT;
        const nk_feedback_template *item =
            nk_feedback_get_template((nk_feedback_rule)rule, variant);
        assert_template(item);
        TEST_ASSERT_EQUAL_INT(rule, item->rule);
        TEST_ASSERT_EQUAL_INT(variant, item->variant);
        TEST_ASSERT_EQUAL_INT(priorities[rule - 1], item->priority);
        char expected[6];
        TEST_ASSERT_EQUAL_INT(5, snprintf(expected, sizeof(expected), "FB-%02d", rule));
        TEST_ASSERT_EQUAL_STRING(expected, item->rule_id);
    }
}

static void test_all_fb11_variants_have_allowed_text(void) {
    for (int variant = NK_FB_VARIANT_SCORE_UP; variant <= NK_FB_VARIANT_TARGET; ++variant) {
        const nk_feedback_template *item =
            nk_feedback_get_template(NK_FB_RULE_11, (nk_feedback_variant)variant);
        assert_template(item);
        TEST_ASSERT_EQUAL_STRING("FB-11", item->rule_id);
        TEST_ASSERT_EQUAL_INT(variant, item->variant);
    }
    const nk_feedback_template *score =
        nk_feedback_get_template(NK_FB_RULE_11, NK_FB_VARIANT_SCORE_UP);
    const nk_feedback_template *regular =
        nk_feedback_get_template(NK_FB_RULE_11, NK_FB_VARIANT_REGULAR);
    const nk_feedback_template *target =
        nk_feedback_get_template(NK_FB_RULE_11, NK_FB_VARIANT_TARGET);
    TEST_ASSERT_NOT_NULL(strstr(score->title, "{avg}"));
    TEST_ASSERT_NOT_NULL(strstr(regular->title, "{range}"));
    TEST_ASSERT_NOT_NULL(strstr(target->title, "{n}"));
}

static void test_undefined_rules_and_variants_return_null(void) {
    TEST_ASSERT_NULL(nk_feedback_get_template(NK_FB_RULE_NONE, NK_FB_VARIANT_DEFAULT));
    TEST_ASSERT_NULL(nk_feedback_get_template((nk_feedback_rule)-1, NK_FB_VARIANT_DEFAULT));
    TEST_ASSERT_NULL(nk_feedback_get_template((nk_feedback_rule)14, NK_FB_VARIANT_DEFAULT));
    TEST_ASSERT_NULL(nk_feedback_get_template(NK_FB_RULE_11, NK_FB_VARIANT_DEFAULT));
    TEST_ASSERT_NULL(nk_feedback_get_template(NK_FB_RULE_11, (nk_feedback_variant)99));
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        if (rule != NK_FB_RULE_11) {
            TEST_ASSERT_NULL(
                nk_feedback_get_template((nk_feedback_rule)rule, NK_FB_VARIANT_SCORE_UP));
        }
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_all_thirteen_rules_have_templates);
    RUN_TEST(test_all_fb11_variants_have_allowed_text);
    RUN_TEST(test_undefined_rules_and_variants_return_null);
    return UNITY_END();
}
