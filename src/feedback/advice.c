#include "advice.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define NK_FB_VALUE_BYTES 128

typedef struct nk_feedback_series {
    double data[NK_FB_NIGHT_CAPACITY];
    size_t count;
    double sum;
} nk_feedback_series;

typedef struct nk_feedback_stats {
    nk_feedback_series onset, bed, weekday, weekend, tst, deficit, sound, silent, score, previous;
    int nights[NK_FB_RULE_COUNT + 1];
    size_t light_indices[7];
    const char *sound_name;
} nk_feedback_stats;

typedef struct nk_feedback_values {
    nk_feedback_text_value items[NK_FB_VALUE_LIMIT];
    char text[NK_FB_VALUE_LIMIT][NK_FB_VALUE_BYTES];
    size_t count;
    nk_result status;
} nk_feedback_values;

static double clock_value(double minutes) {
    double value = fmod(minutes, 1440.0);
    return value < 0.0 ? value + 1440.0 : value;
}

static double relative_clock(double minutes) {
    double value = clock_value(minutes);
    return value >= 1080.0 ? value - 1080.0 : value + 360.0;
}

static void add(nk_feedback_series *series, double value) {
    series->data[series->count++] = value;
    series->sum += value;
}

static int compare_values(const void *left, const void *right) {
    double a = *(const double *)left;
    double b = *(const double *)right;
    return (a > b) - (a < b);
}

static double median(nk_feedback_series *series) {
    qsort(series->data, series->count, sizeof(series->data[0]), compare_values);
    size_t mid = series->count / 2;
    return series->count % 2 ? series->data[mid]
                             : (series->data[mid - 1] + series->data[mid]) / 2.0;
}

static nk_result collect(const nk_feedback_rule_input *input,
                         const nk_feedback_advice_context *context, nk_feedback_stats *stats) {
    for (size_t i = 0; i < input->night_count; ++i) {
        const nk_feedback_night *night = &input->nights[i];
        const nk_feedback_night_detail *detail = &context->nights[i];
        nk_optional_double clocks[] = {detail->bed_clock_min, detail->wake_clock_min,
                                       detail->light_clock_min};
        int has_detail = detail->sound_name != NULL;
        for (size_t j = 0; j < sizeof(clocks) / sizeof(clocks[0]); ++j) {
            if (clocks[j].has_value) {
                has_detail = 1;
                if (!isfinite(clocks[j].value)) {
                    return NK_ERROR_FORMAT;
                }
            }
        }
        if (has_detail && detail->days_ago != night->days_ago) {
            return NK_ERROR_FORMAT;
        }
        if (night->quality != NK_ANALYSIS_QUALITY_OK || night->days_ago >= 14) {
            continue;
        }
        if (night->days_ago >= 7) {
            if (night->score.has_value) {
                add(&stats->previous, night->score.value);
            }
            continue;
        }
        if (night->score.has_value) {
            add(&stats->score, night->score.value);
        }
        if (night->onset_clock_min.has_value) {
            double value = relative_clock(night->onset_clock_min.value);
            add(&stats->onset, value);
            if (night->weekend.has_value) {
                add(night->weekend.value ? &stats->weekend : &stats->weekday, value);
            }
        }
        if (detail->bed_clock_min.has_value) {
            add(&stats->bed, relative_clock(detail->bed_clock_min.value));
        }
        if (night->tst_min.has_value) {
            add(&stats->tst, night->tst_min.value);
            if (night->tst_min.value < input->target_sleep_min) {
                add(&stats->deficit, input->target_sleep_min - night->tst_min.value);
            } else {
                ++stats->nights[NK_FB_RULE_11];
            }
        }
        if (night->sol_min.has_value) {
            stats->nights[NK_FB_RULE_04] += night->sol_min.value > 30.0;
            if (night->sound.has_value) {
                add(night->sound.value ? &stats->sound : &stats->silent, night->sol_min.value);
                if (night->sound.value && stats->sound_name == NULL && detail->sound_name != NULL &&
                    detail->sound_name[0] != '\0') {
                    stats->sound_name = detail->sound_name;
                }
            }
        }
        stats->nights[NK_FB_RULE_06] +=
            night->noise_awakenings.has_value && night->noise_awakenings.value >= 2;
        if (night->wake_early_min.has_value && night->wake_early_min.value >= 30.0 &&
            night->light_rise_lx.has_value && night->light_rise_lx.value >= 10.0) {
            stats->light_indices[stats->nights[NK_FB_RULE_07]++] = i;
        }
        stats->nights[NK_FB_RULE_08] += night->snoozes.has_value && night->snoozes.value >= 2;
        stats->nights[NK_FB_RULE_10] +=
            night->snore_min.has_value && night->snore_min.value >= 30.0;
    }
    return NK_OK;
}

static char *new_value(nk_feedback_values *values, const char *name) {
    if (values->status != NK_OK) {
        return NULL;
    }
    if (values->count == NK_FB_VALUE_LIMIT) {
        values->status = NK_ERROR_FORMAT;
        return NULL;
    }
    size_t index = values->count++;
    values->items[index] = (nk_feedback_text_value){name, values->text[index]};
    return values->text[index];
}

static void put_time(nk_feedback_values *values, const char *name, double minutes, int clock) {
    char *text = new_value(values, name);
    if (text != NULL) {
        values->status = clock ? nk_feedback_format_clock(minutes, text, NK_FB_VALUE_BYTES)
                               : nk_feedback_format_duration(minutes, text, NK_FB_VALUE_BYTES);
    }
}

static void put_number(nk_feedback_values *values, const char *name, double number, int integer) {
    char *text = new_value(values, name);
    if (text != NULL) {
        int count = integer ? snprintf(text, NK_FB_VALUE_BYTES, "%d", (int)number)
                            : snprintf(text, NK_FB_VALUE_BYTES, "%.1f", number);
        if (count < 0 || count >= NK_FB_VALUE_BYTES) {
            values->status = NK_ERROR_FORMAT;
        }
    }
}

static void put_text(nk_feedback_values *values, const char *name, const char *source) {
    char *text = new_value(values, name);
    if (text != NULL) {
        int count = snprintf(text, NK_FB_VALUE_BYTES, "%s", source);
        if (count < 0 || count >= NK_FB_VALUE_BYTES) {
            values->status = NK_ERROR_FORMAT;
        }
    }
}

static nk_result light_times(const nk_feedback_stats *stats,
                             const nk_feedback_advice_context *context, char *wake, char *light) {
    size_t wake_used = 0, light_used = 0;
    for (int n = 0; n < stats->nights[NK_FB_RULE_07]; ++n) {
        const nk_feedback_night_detail *detail = &context->nights[stats->light_indices[n]];
        if (!detail->wake_clock_min.has_value || !detail->light_clock_min.has_value ||
            clock_value(clock_value(detail->wake_clock_min.value) -
                        clock_value(detail->light_clock_min.value)) > 20.0) {
            return NK_ERROR_FORMAT;
        }
        char a[32], b[32];
        nk_result status = nk_feedback_format_clock(detail->wake_clock_min.value, a, sizeof(a));
        if (status == NK_OK) {
            status = nk_feedback_format_clock(detail->light_clock_min.value, b, sizeof(b));
        }
        if (status != NK_OK) {
            return status;
        }
        int x = snprintf(wake + wake_used, NK_FB_VALUE_BYTES - wake_used, "%s%s", n ? "、" : "", a);
        int y =
            snprintf(light + light_used, NK_FB_VALUE_BYTES - light_used, "%s%s", n ? "、" : "", b);
        if (x < 0 || y < 0 || (size_t)x >= NK_FB_VALUE_BYTES - wake_used ||
            (size_t)y >= NK_FB_VALUE_BYTES - light_used) {
            return NK_ERROR_FORMAT;
        }
        wake_used += (size_t)x;
        light_used += (size_t)y;
    }
    return NK_OK;
}

static void set_action(nk_feedback_action *action, nk_feedback_action_type type, double value) {
    int setting = type >= NK_FB_ACTION_SET_REMINDER && type <= NK_FB_ACTION_SET_CURTAIN_LEAD;
    int minutes = type == NK_FB_ACTION_SET_CURTAIN_LEAD
                      ? (int)value
                      : (int)floor(clock_value(value) + 0.5) % 1440;
    *action = (nk_feedback_action){type, minutes, setting};
}

nk_result nk_feedback_build_advice(const nk_feedback_rule_input *input,
                                   const nk_feedback_choice *choice,
                                   const nk_feedback_advice_context *context,
                                   nk_feedback_advice *out_advice) {
    if (choice == NULL || out_advice == NULL || choice->rule < NK_FB_RULE_01 ||
        choice->rule > NK_FB_RULE_13 ||
        nk_feedback_get_template(choice->rule, choice->variant) == NULL ||
        (choice->is_fallback != 0 && choice->is_fallback != 1) ||
        (choice->is_fallback && choice->rule != NK_FB_RULE_09)) {
        return NK_ERROR_ARGUMENT;
    }
    nk_feedback_rule_result rules;
    nk_result status = nk_feedback_evaluate_rules(input, &rules);
    if (status != NK_OK) {
        return status;
    }
    if (choice->is_fallback
            ? input->night_count < 3
            : !rules.matched[choice->rule] ||
                  (choice->rule == NK_FB_RULE_11 && choice->variant != rules.fb11_variant)) {
        return NK_ERROR_FORMAT;
    }

    nk_feedback_advice_context defaults = {0};
    if (context == NULL) {
        context = &defaults;
    }
    if ((context->alarm_clock_min.has_value && !isfinite(context->alarm_clock_min.value)) ||
        (context->automode_on.has_value && context->automode_on.value != 0 &&
         context->automode_on.value != 1)) {
        return NK_ERROR_ARGUMENT;
    }

    nk_feedback_stats stats = {0};
    status = collect(input, context, &stats);
    if (status != NK_OK) {
        return status;
    }
    nk_feedback_values values = {0};
    nk_feedback_advice advice = {0};
    double time;
    int connected = input->curtain_connected.has_value && input->curtain_connected.value;

    switch (choice->rule) {
    case NK_FB_RULE_01:
        time = median(&stats.onset) + 1080.0;
        put_time(&values, "median", time, 1);
        put_time(&values, "reminder", time, 1);
        put_time(&values, "earliest", stats.onset.data[0] + 1080.0, 1);
        put_time(&values, "latest", stats.onset.data[stats.onset.count - 1] + 1080.0, 1);
        put_time(&values, "range", stats.onset.data[stats.onset.count - 1] - stats.onset.data[0],
                 0);
        set_action(&advice.action, NK_FB_ACTION_SET_REMINDER, time);
        break;

    case NK_FB_RULE_02: {
        double weekday = median(&stats.weekday), weekend = median(&stats.weekend);
        put_time(&values, "weekday_median", weekday + 1080.0, 1);
        put_time(&values, "weekend_median", weekend + 1080.0, 1);
        put_time(&values, "diff", weekend - weekday, 0);
        break;
    }

    case NK_FB_RULE_03:
        if (stats.bed.count < 3) {
            return NK_ERROR_FORMAT;
        }
        time = median(&stats.bed) + 1080.0 - 15.0;
        put_time(&values, "target", input->target_sleep_min, 0);
        put_time(&values, "short", stats.deficit.sum / stats.deficit.count, 0);
        put_number(&values, "n", stats.deficit.count, 1);
        put_time(&values, "avg_tst", stats.tst.sum / stats.tst.count, 0);
        put_time(&values, "suggest_bed", time, 1);
        set_action(&advice.action, NK_FB_ACTION_SET_REMINDER, time);
        break;

    case NK_FB_RULE_04:
        put_number(&values, "n", stats.nights[NK_FB_RULE_04], 1);
        set_action(&advice.action, NK_FB_ACTION_OPEN_SOUND, 0);
        break;

    case NK_FB_RULE_05:
        if (stats.sound_name == NULL) {
            return NK_ERROR_FORMAT;
        }
        put_time(&values, "with_sol", stats.sound.sum / stats.sound.count, 0);
        put_time(&values, "without_sol", stats.silent.sum / stats.silent.count, 0);
        put_time(&values, "diff",
                 stats.silent.sum / stats.silent.count - stats.sound.sum / stats.sound.count, 0);
        put_number(&values, "n_with", stats.sound.count, 1);
        put_number(&values, "n_without", stats.silent.count, 1);
        put_text(&values, "sound_name", stats.sound_name);
        set_action(&advice.action, NK_FB_ACTION_OPEN_SOUND, 0);
        break;

    case NK_FB_RULE_06:
    case NK_FB_RULE_08:
    case NK_FB_RULE_10:
        put_number(&values, "n", stats.nights[choice->rule], 1);
        if (choice->rule == NK_FB_RULE_08 && connected && context->automode_on.has_value) {
            if (context->automode_on.value) {
                set_action(&advice.action, NK_FB_ACTION_SET_CURTAIN_LEAD, 10);
            } else if (context->alarm_clock_min.has_value) {
                set_action(&advice.action, NK_FB_ACTION_SET_CURTAIN_OPEN,
                           clock_value(context->alarm_clock_min.value) - 10.0);
            }
        }
        break;

    case NK_FB_RULE_07: {
        if (!context->alarm_clock_min.has_value) {
            return NK_ERROR_FORMAT;
        }
        char wake[NK_FB_VALUE_BYTES] = {0}, light[NK_FB_VALUE_BYTES] = {0};
        status = light_times(&stats, context, wake, light);
        if (status != NK_OK) {
            return status;
        }
        put_number(&values, "n", stats.nights[NK_FB_RULE_07], 1);
        put_text(&values, "wake_times", wake);
        put_text(&values, "light_times", light);
        put_time(&values, "alarm", context->alarm_clock_min.value, 1);
        if (connected && context->automode_on.has_value) {
            set_action(&advice.action,
                       context->automode_on.value ? NK_FB_ACTION_SET_CURTAIN_LEAD
                                                  : NK_FB_ACTION_SET_CURTAIN_OPEN,
                       context->automode_on.value ? 0.0 : context->alarm_clock_min.value);
        }
        break;
    }

    case NK_FB_RULE_09:
        if (!choice->is_fallback) {
            set_action(&advice.action, NK_FB_ACTION_OPEN_CURTAIN_SETUP, 0);
        }
        break;

    case NK_FB_RULE_11:
        if (choice->variant == NK_FB_VARIANT_SCORE_UP) {
            put_number(&values, "avg", stats.score.sum / stats.score.count, 0);
            put_number(
                &values, "diff",
                stats.score.sum / stats.score.count - stats.previous.sum / stats.previous.count, 0);
        } else if (choice->variant == NK_FB_VARIANT_REGULAR) {
            qsort(stats.onset.data, stats.onset.count, sizeof(stats.onset.data[0]), compare_values);
            put_time(&values, "range",
                     stats.onset.data[stats.onset.count - 1] - stats.onset.data[0], 0);
        } else {
            put_number(&values, "n", stats.nights[NK_FB_RULE_11], 1);
        }
        break;

    case NK_FB_RULE_13:
        set_action(&advice.action, NK_FB_ACTION_OPEN_PLACEMENT_CHECK, 0);
        break;

    default:
        break;
    }

    if (values.status != NK_OK) {
        return values.status;
    }
    status = nk_feedback_render(choice, values.items, values.count, &advice.message);
    if (status == NK_OK) {
        *out_advice = advice;
    }
    return status;
}
