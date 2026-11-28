#include "rules.h"

#include <math.h>
#include <stdlib.h>

/* 各統計は入力夜数以下。日付の重複を拒否し、同じ夜を重ねて数えない。 */
typedef struct nk_feedback_samples {
    double values[NK_FB_NIGHT_CAPACITY];
    size_t count;
    double sum;
} nk_feedback_samples;

static void add_sample(nk_feedback_samples *data, double value) {
    data->values[data->count++] = value;
    data->sum += value;
}

static int compare_values(const void *left, const void *right) {
    double a = *(const double *)left;
    double b = *(const double *)right;
    return (a > b) - (a < b);
}

static double median(nk_feedback_samples *data) {
    qsort(data->values, data->count, sizeof(data->values[0]), compare_values);
    size_t mid = data->count / 2;
    return data->count % 2 ? data->values[mid] : (data->values[mid - 1] + data->values[mid]) / 2.0;
}

static double onset_relative(double value) {
    double clock = fmod(value, 1440.0);
    if (clock < 0.0) {
        clock += 1440.0;
    }
    return clock >= 1080.0 ? clock - 1080.0 : clock + 360.0;
}

static int valid_bool(nk_optional_int value) {
    return !value.has_value || value.value == 0 || value.value == 1;
}

static int valid_night(const nk_feedback_night *night) {
    if (night->days_ago < 0 || night->quality < NK_ANALYSIS_QUALITY_OK ||
        night->quality > NK_ANALYSIS_QUALITY_FAILED || !valid_bool(night->weekend) ||
        !valid_bool(night->sound) ||
        (night->score.has_value && (night->score.value < 0 || night->score.value > 100)) ||
        (night->snoozes.has_value && night->snoozes.value < 0) ||
        (night->noise_awakenings.has_value && night->noise_awakenings.value < 0)) {
        return 0;
    }

    nk_optional_double times[] = {night->tst_min, night->sol_min, night->snore_min};
    for (size_t i = 0; i < sizeof(times) / sizeof(times[0]); ++i) {
        if (times[i].has_value &&
            (!isfinite(times[i].value) || times[i].value < 0.0 || times[i].value > 840.0)) {
            return 0;
        }
    }

    nk_optional_double other[] = {night->onset_clock_min, night->wake_early_min,
                                  night->light_rise_lx};
    for (size_t i = 0; i < sizeof(other) / sizeof(other[0]); ++i) {
        if (other[i].has_value && !isfinite(other[i].value)) {
            return 0;
        }
    }
    return 1;
}

nk_result nk_feedback_evaluate_rules(const nk_feedback_rule_input *input,
                                     nk_feedback_rule_result *out_result) {
    if (input == NULL || out_result == NULL || input->night_count > NK_FB_NIGHT_CAPACITY ||
        (input->night_count != 0 && input->nights == NULL) || input->target_sleep_min < 360 ||
        input->target_sleep_min > 540 || !valid_bool(input->curtain_connected) ||
        !valid_bool(input->curtain_before_alarm)) {
        return NK_ERROR_ARGUMENT;
    }

    nk_feedback_rule_result result = {0};
    nk_feedback_samples onsets = {0}, weekdays = {0}, weekends = {0};
    nk_feedback_samples with_sound = {0}, without_sound = {0}, scores_now = {0},
                        scores_before = {0};
    int short_nights = 0, long_sol = 0, noise_nights = 0, light_nights = 0;
    int snooze_nights = 0, snore_nights = 0, target_nights = 0, concern_nights = 0;
    int placement_nights = 0;

    for (size_t i = 0; i < input->night_count; ++i) {
        const nk_feedback_night *night = &input->nights[i];
        if (!valid_night(night) || (i > 0 && night->days_ago <= input->nights[i - 1].days_ago)) {
            return NK_ERROR_FORMAT;
        }

        if (i < 5 && night->quality == NK_ANALYSIS_QUALITY_INSUFFICIENT &&
            (night->reasons & (NK_ANALYSIS_Q05 | NK_ANALYSIS_Q07))) {
            ++placement_nights;
        }
        if (night->quality != NK_ANALYSIS_QUALITY_OK || night->days_ago >= 14) {
            continue;
        }

        ++result.ok_nights14;
        if ((night->sol_min.has_value && night->sol_min.value > 30.0) ||
            (night->tst_min.has_value && night->tst_min.value < 360.0)) {
            ++concern_nights;
        }
        if (night->days_ago >= 7) {
            if (night->score.has_value) {
                add_sample(&scores_before, night->score.value);
            }
            continue;
        }

        ++result.ok_nights7;
        if (night->score.has_value) {
            add_sample(&scores_now, night->score.value);
        }
        if (night->onset_clock_min.has_value) {
            double onset = onset_relative(night->onset_clock_min.value);
            add_sample(&onsets, onset);
            if (night->weekend.has_value) {
                add_sample(night->weekend.value ? &weekends : &weekdays, onset);
            }
        }
        if (night->tst_min.has_value) {
            /* AI-5の「30分以上短い」に合わせ、30分ちょうども含める。 */
            short_nights += night->tst_min.value <= input->target_sleep_min - 30;
            target_nights += night->tst_min.value >= input->target_sleep_min;
        }
        if (night->sol_min.has_value) {
            long_sol += night->sol_min.value > 30.0;
            if (night->sound.has_value) {
                add_sample(night->sound.value ? &with_sound : &without_sound, night->sol_min.value);
            }
        }

        noise_nights += night->noise_awakenings.has_value && night->noise_awakenings.value >= 2;
        light_nights += night->wake_early_min.has_value && night->wake_early_min.value >= 30.0 &&
                        night->light_rise_lx.has_value && night->light_rise_lx.value >= 10.0;
        snooze_nights += night->snoozes.has_value && night->snoozes.value >= 2;
        snore_nights += night->snore_min.has_value && night->snore_min.value >= 30.0;
    }

    double range = 0.0;
    if (onsets.count != 0) {
        /* 18時起点で並べ、23時と翌1時を2時間の幅として扱う。 */
        qsort(onsets.values, onsets.count, sizeof(onsets.values[0]), compare_values);
        range = onsets.values[onsets.count - 1] - onsets.values[0];
    }

    result.matched[NK_FB_RULE_01] = onsets.count >= 4 && range >= 90.0;
    result.matched[NK_FB_RULE_02] =
        weekdays.count >= 2 && weekends.count >= 1 && median(&weekends) - median(&weekdays) >= 60.0;
    result.matched[NK_FB_RULE_03] = short_nights >= 3;
    result.matched[NK_FB_RULE_04] = long_sol >= 3;
    result.matched[NK_FB_RULE_05] =
        with_sound.count >= 2 && without_sound.count >= 2 &&
        without_sound.sum / without_sound.count - with_sound.sum / with_sound.count >= 5.0;
    result.matched[NK_FB_RULE_06] = noise_nights >= 2;
    result.matched[NK_FB_RULE_07] = light_nights >= 2;
    result.matched[NK_FB_RULE_08] = input->curtain_connected.has_value &&
                                    input->curtain_connected.value && snooze_nights >= 3 &&
                                    input->curtain_before_alarm.has_value &&
                                    !input->curtain_before_alarm.value;
    result.matched[NK_FB_RULE_09] = input->curtain_connected.has_value &&
                                    !input->curtain_connected.value && result.ok_nights7 >= 3;
    result.matched[NK_FB_RULE_10] = snore_nights >= 3;

    if (scores_now.count >= 3 && scores_before.count >= 3 &&
        scores_now.sum / scores_now.count - scores_before.sum / scores_before.count >= 5.0) {
        result.fb11_variant = NK_FB_VARIANT_SCORE_UP;
    } else if (onsets.count >= 3 && range < 60.0) {
        result.fb11_variant = NK_FB_VARIANT_REGULAR;
    } else if (target_nights >= 4) {
        result.fb11_variant = NK_FB_VARIANT_TARGET;
    }
    result.matched[NK_FB_RULE_11] = result.fb11_variant != NK_FB_VARIANT_DEFAULT;
    result.matched[NK_FB_RULE_12] =
        result.ok_nights14 >= 10 && concern_nights * 10 >= result.ok_nights14 * 7;
    result.matched[NK_FB_RULE_13] = placement_nights >= 2;

    *out_result = result;
    return NK_OK;
}
