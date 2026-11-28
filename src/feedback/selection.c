#include "selection.h"

typedef struct nk_feedback_ranked_choice {
    nk_feedback_choice choice;
    int rank;
    int priority;
} nk_feedback_ranked_choice;

static int valid_age(nk_optional_int age) {
    return !age.has_value || age.value >= 0;
}

static int waiting(nk_optional_int age, int days) {
    return age.has_value && age.value < days;
}

static int allowed(nk_feedback_rule rule, const nk_feedback_selection_context *context) {
    const nk_feedback_rule_history *history = &context->history[rule];
    if (waiting(history->closed_days_ago, 7) || waiting(history->applied_days_ago, 14)) {
        return 0;
    }
    if (rule == NK_FB_RULE_12) {
        return !waiting(history->shown_days_ago, 30);
    }
    return !waiting(history->shown_days_ago, 3) || context->evidence_changed[rule];
}

static int before(const nk_feedback_ranked_choice *left, const nk_feedback_ranked_choice *right) {
    if ((left->choice.rule == NK_FB_RULE_12) != (right->choice.rule == NK_FB_RULE_12)) {
        return right->choice.rule == NK_FB_RULE_12;
    }
    return left->rank != right->rank ? left->rank > right->rank
                                     : left->choice.rule < right->choice.rule;
}

static void add_choice(nk_feedback_ranked_choice *choices, size_t *count, nk_feedback_rule rule,
                       nk_feedback_variant variant, int fallback,
                       const nk_feedback_selection_context *context) {
    const nk_feedback_template *item = nk_feedback_get_template(rule, variant);
    const nk_feedback_rule_history *history = &context->history[rule];
    int first = !history->shown_days_ago.has_value && !history->closed_days_ago.has_value &&
                !history->applied_days_ago.has_value;
    nk_feedback_ranked_choice value = {.choice = {rule, variant, fallback},
                                       .rank = item->priority * 2 + first,
                                       .priority = item->priority};
    size_t pos = *count;
    while (pos > 0 && before(&value, &choices[pos - 1])) {
        choices[pos] = choices[pos - 1];
        --pos;
    }
    choices[pos] = value;
    ++*count;
}

nk_result nk_feedback_select(const nk_feedback_rule_result *candidates,
                             const nk_feedback_selection_context *context,
                             nk_feedback_selection *out_selection) {
    if (candidates == NULL || context == NULL || out_selection == NULL ||
        context->recorded_nights < 0) {
        return NK_ERROR_ARGUMENT;
    }
    if (candidates->matched[0] != 0 || candidates->ok_nights7 < 0 || candidates->ok_nights7 > 7 ||
        candidates->ok_nights14 < candidates->ok_nights7 || candidates->ok_nights14 > 14 ||
        candidates->ok_nights14 > context->recorded_nights) {
        return NK_ERROR_FORMAT;
    }
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        const nk_feedback_rule_history *history = &context->history[rule];
        if (!valid_age(history->shown_days_ago) || !valid_age(history->closed_days_ago) ||
            !valid_age(history->applied_days_ago) ||
            (context->evidence_changed[rule] != 0 && context->evidence_changed[rule] != 1)) {
            return NK_ERROR_ARGUMENT;
        }
        if (candidates->matched[rule] != 0 && candidates->matched[rule] != 1) {
            return NK_ERROR_FORMAT;
        }
    }

    int positive = candidates->matched[NK_FB_RULE_11];
    if ((positive && (candidates->fb11_variant < NK_FB_VARIANT_SCORE_UP ||
                      candidates->fb11_variant > NK_FB_VARIANT_TARGET)) ||
        (!positive && candidates->fb11_variant != NK_FB_VARIANT_DEFAULT)) {
        return NK_ERROR_FORMAT;
    }

    nk_feedback_selection result = {0};
    nk_feedback_ranked_choice choices[NK_FB_RULE_COUNT];
    size_t count = 0;
    int has_home = 0;
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        if (candidates->matched[rule] && allowed((nk_feedback_rule)rule, context)) {
            nk_feedback_variant variant =
                rule == NK_FB_RULE_11 ? candidates->fb11_variant : NK_FB_VARIANT_DEFAULT;
            add_choice(choices, &count, (nk_feedback_rule)rule, variant, 0, context);
            has_home |= rule != NK_FB_RULE_12;
        }
    }
    if (!has_home && context->recorded_nights >= 3 && allowed(NK_FB_RULE_09, context)) {
        /* 根拠なしにFB-11の成果を作らず、一般的な朝の案内を使う。 */
        add_choice(choices, &count, NK_FB_RULE_09, NK_FB_VARIANT_DEFAULT, 1, context);
    }

    int has_high = 0;
    nk_feedback_choice positive_choice = {0};
    for (size_t i = 0; i < count; ++i) {
        if (choices[i].choice.rule != NK_FB_RULE_12 && result.home.rule == NK_FB_RULE_NONE) {
            result.home = choices[i].choice;
        }
        has_high |= choices[i].priority == 3;
        if (choices[i].choice.rule == NK_FB_RULE_11) {
            positive_choice = choices[i].choice;
        }
    }
    if (!has_high && positive_choice.rule != NK_FB_RULE_NONE) {
        result.home = positive_choice;
    }

    result.list_count = count < NK_FB_LIST_CAPACITY ? count : NK_FB_LIST_CAPACITY;
    int positive_in_list = 0;
    for (size_t i = 0; i < result.list_count; ++i) {
        result.list[i] = choices[i].choice;
        positive_in_list |= result.list[i].rule == NK_FB_RULE_11;
    }
    if (positive_choice.rule != NK_FB_RULE_NONE && !positive_in_list) {
        result.list[result.list_count - 1] = positive_choice;
    }
    if (count == 0 && context->recorded_nights < 3) {
        result.nights_until_advice = 3 - context->recorded_nights;
    }

    *out_selection = result;
    return NK_OK;
}
