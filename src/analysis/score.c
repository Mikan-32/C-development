#include "score.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

nk_analysis_score_context nk_analysis_score_default_context(void) {
    return (nk_analysis_score_context){.target_sleep_min = 420};
}

static double linear_rate(double value, double full, double zero) {
    if (full > zero) {
        return value >= full ? 1.0 : value <= zero ? 0.0 : (value - zero) / (full - zero);
    }
    return value <= full ? 1.0 : value >= zero ? 0.0 : (zero - value) / (zero - full);
}

static double latency_rate(double minutes) {
    return minutes <= 15.0   ? 1.0
           : minutes <= 30.0 ? 0.8
           : minutes <= 45.0 ? 0.55
           : minutes <= 60.0 ? 0.3
                             : 0.1;
}

static double clock_minutes(double value) {
    double minutes = fmod(value, 1440.0);
    return minutes < 0.0 ? minutes + 1440.0 : minutes;
}

static nk_result regularity_rate(const nk_analysis_score_context *context,
                                 nk_optional_double *out_rate) {
    if (!context->onset_clock_min.has_value) {
        return NK_OK;
    }
    if (!isfinite(context->onset_clock_min.value)) {
        return NK_ERROR_ARGUMENT;
    }

    double times[NK_SCORE_HISTORY_DAYS];
    size_t count = 0;

    for (size_t i = 0; i < NK_SCORE_HISTORY_DAYS; ++i) {
        const nk_analysis_score_history_night *night = &context->history[i];
        if (!night->onset_clock_min.has_value) {
            continue;
        }
        if (night->quality < NK_ANALYSIS_QUALITY_OK ||
            night->quality > NK_ANALYSIS_QUALITY_FAILED) {
            return NK_ERROR_ARGUMENT;
        }
        if (night->quality != NK_ANALYSIS_QUALITY_OK) {
            continue;
        }
        if (!isfinite(night->onset_clock_min.value)) {
            return NK_ERROR_ARGUMENT;
        }

        /* 18時起点に並べ、日付をまたぐ寝つき時刻の中央値を求める。 */
        double value = clock_minutes(night->onset_clock_min.value - 1080.0);
        size_t j = count;
        while (j > 0 && times[j - 1] > value) {
            times[j] = times[j - 1];
            --j;
        }
        times[j] = value;
        ++count;
    }

    if (count >= 3) {
        double median =
            count % 2 ? times[count / 2] : (times[count / 2 - 1] + times[count / 2]) / 2.0;
        median = clock_minutes(median + 1080.0);
        double difference = fabs(clock_minutes(context->onset_clock_min.value) - median);
        if (difference > 720.0) {
            difference = 1440.0 - difference;
        }
        *out_rate = (nk_optional_double){1, linear_rate(difference, 30.0, 150.0)};
    }
    return NK_OK;
}

static nk_result round_value(double value, int digits, double *out_value) {
    /* 参照実装と同じ偶数丸めを使い、内訳の丸めは総得点に混ぜない。 */
    char text[32];
    int count = snprintf(text, sizeof(text), "%.*f", digits, value);
    if (count < 0 || (size_t)count >= sizeof(text)) {
        return NK_ERROR_FORMAT;
    }
    char *end;
    double rounded = strtod(text, &end);
    if (*end != '\0' || !isfinite(rounded)) {
        return NK_ERROR_FORMAT;
    }
    *out_value = rounded;
    return NK_OK;
}

static void choose_focus(const int weights[NK_SCORE_PART_COUNT], nk_analysis_score_result *result) {
    /* 配点の大きい順。達成率が同じなら先の項目を残す。 */
    static const nk_analysis_score_part order[] = {NK_SCORE_PART_DURATION, NK_SCORE_PART_CONTINUITY,
                                                   NK_SCORE_PART_LATENCY, NK_SCORE_PART_EFFICIENCY,
                                                   NK_SCORE_PART_REGULARITY};
    double lowest = 0.9;
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i) {
        nk_analysis_score_part part = order[i];
        if (!result->parts[part].has_value) {
            continue;
        }
        double rate = result->parts[part].value / weights[part];
        if (rate < lowest) {
            lowest = rate;
            result->has_focus = 1;
            result->focus = part;
        }
    }
}

static nk_analysis_score_label choose_label(int score, int reference_only) {
    return reference_only ? NK_SCORE_LABEL_REFERENCE
           : score >= 85  ? NK_SCORE_LABEL_VERY_GOOD
           : score >= 70  ? NK_SCORE_LABEL_GOOD
           : score >= 55  ? NK_SCORE_LABEL_FAIR
                          : NK_SCORE_LABEL_RECOVERY;
}

nk_result nk_analysis_calculate_score(const nk_analysis_quality_result *quality,
                                      const nk_analysis_metrics *metrics,
                                      const nk_analysis_score_context *context,
                                      nk_analysis_score_result *out_result) {
    nk_analysis_score_context defaults = nk_analysis_score_default_context();
    if (context == NULL) {
        context = &defaults;
    }
    if (quality == NULL || metrics == NULL || out_result == NULL ||
        quality->quality < NK_ANALYSIS_QUALITY_OK ||
        quality->quality > NK_ANALYSIS_QUALITY_FAILED || context->target_sleep_min < 360 ||
        context->target_sleep_min > 540) {
        return NK_ERROR_ARGUMENT;
    }

    nk_analysis_score_result result = {0};
    if (quality->quality == NK_ANALYSIS_QUALITY_FAILED || (quality->reasons & NK_ANALYSIS_Q07)) {
        *out_result = result;
        return NK_OK;
    }

    nk_optional_double values[] = {metrics->tst_min, metrics->sol_min, metrics->waso_min,
                                   metrics->se};
    for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        if (values[i].has_value && (!isfinite(values[i].value) || values[i].value < 0.0 ||
                                    (i == NK_SCORE_PART_EFFICIENCY && values[i].value > 1.0))) {
            return NK_ERROR_FORMAT;
        }
    }

    nk_optional_double rates[NK_SCORE_PART_COUNT] = {0};
    if (metrics->tst_min.has_value) {
        rates[NK_SCORE_PART_DURATION] =
            (nk_optional_double){1, linear_rate(metrics->tst_min.value, context->target_sleep_min,
                                                context->target_sleep_min - 180.0)};
    }
    if (metrics->sol_min.has_value) {
        rates[NK_SCORE_PART_LATENCY] =
            (nk_optional_double){1, latency_rate(metrics->sol_min.value)};
    }
    if (metrics->waso_min.has_value) {
        rates[NK_SCORE_PART_CONTINUITY] =
            (nk_optional_double){1, linear_rate(metrics->waso_min.value, 20.0, 120.0)};
    }
    if (metrics->se.has_value) {
        rates[NK_SCORE_PART_EFFICIENCY] =
            (nk_optional_double){1, linear_rate(metrics->se.value, 0.85, 0.60)};
    }

    nk_result status = regularity_rate(context, &rates[NK_SCORE_PART_REGULARITY]);
    if (status != NK_OK) {
        return status;
    }

    static const int weights[NK_SCORE_PART_COUNT] = {30, 15, 25, 15, 15};
    double total = 0.0;
    for (size_t i = 0; i < NK_SCORE_PART_COUNT; ++i) {
        if (rates[i].has_value) {
            result.usable_weight += weights[i];
            total += weights[i] * rates[i].value;
        }
    }
    if (result.usable_weight < 70) {
        *out_result = result;
        return NK_OK;
    }

    for (size_t i = 0; i < NK_SCORE_PART_COUNT; ++i) {
        if (rates[i].has_value) {
            double points;
            status = round_value(weights[i] * rates[i].value, 2, &points);
            if (status != NK_OK) {
                return status;
            }
            result.parts[i] = (nk_optional_double){1, points};
        }
    }
    choose_focus(weights, &result);

    double score;
    status = round_value(100.0 * total / result.usable_weight, 0, &score);
    if (status != NK_OK) {
        return status;
    }
    result.score = (nk_optional_int){1, (int)score};
    result.reference_only = quality->quality == NK_ANALYSIS_QUALITY_INSUFFICIENT;
    result.label = choose_label(result.score.value, result.reference_only);
    *out_result = result;
    return NK_OK;
}
