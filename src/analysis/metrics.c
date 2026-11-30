#include "metrics.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define NK_METRICS_EPOCH_MS         INT64_C(30000)
#define NK_METRICS_MINUTE_MS        60000.0
#define NK_METRICS_AWAKENING_EPOCHS 4

static int is_sleep(uint8_t stage) {
    return stage == NK_STAGE_LIGHT || stage == NK_STAGE_DEEP;
}

static nk_result round_efficiency(int64_t sleep_ms, int64_t known_ms, nk_optional_double *out_se) {
    if (known_ms <= 0) {
        return NK_ERROR_FORMAT;
    }

    /* round()の四捨五入ではなく、参照実装の小数4桁への偶数丸めに合わせる。 */
    char text[32];
    int count = snprintf(text, sizeof(text), "%.4f", (double)sleep_ms / (double)known_ms);
    if (count < 0 || (size_t)count >= sizeof(text)) {
        return NK_ERROR_FORMAT;
    }

    char *end;
    double value = strtod(text, &end);
    if (*end != '\0' || !isfinite(value)) {
        return NK_ERROR_FORMAT;
    }

    *out_se = (nk_optional_double){1, value};
    return NK_OK;
}

nk_result nk_analysis_calculate_metrics(const nk_analysis_quality_input *input,
                                        const nk_analysis_stage_result *stages,
                                        nk_analysis_metrics *out_metrics) {
    if (input == NULL || stages == NULL || out_metrics == NULL) {
        return NK_ERROR_ARGUMENT;
    }

    nk_analysis_quality_result quality;
    nk_result status = nk_analysis_judge_quality(input, &quality);
    if (status != NK_OK) {
        return status;
    }

    int failed = quality.quality == NK_ANALYSIS_QUALITY_FAILED;
    if (stages->quality.quality != quality.quality || stages->quality.reasons != quality.reasons ||
        stages->quality.valid_ms != quality.valid_ms ||
        stages->stage_count != (failed ? 0 : input->epoch_count) || stages->onset_idx < -1 ||
        stages->final_sleep_idx < -1 ||
        ((stages->onset_idx < 0) != (stages->final_sleep_idx < 0)) ||
        (failed && stages->onset_idx != -1)) {
        return NK_ERROR_FORMAT;
    }

    int has_interval = stages->onset_idx >= 0;
    if (has_interval && ((size_t)stages->onset_idx >= input->epoch_count ||
                         (size_t)stages->final_sleep_idx >= input->epoch_count ||
                         stages->final_sleep_idx < stages->onset_idx ||
                         !is_sleep(stages->stages[stages->onset_idx]) ||
                         !is_sleep(stages->stages[stages->final_sleep_idx]))) {
        return NK_ERROR_FORMAT;
    }

    int64_t duration_ms = input->end_ms - input->start_ms;
    int64_t known_ms = 0;
    int64_t light_ms = 0;
    int64_t deep_ms = 0;
    int64_t wake_ms = 0;
    int64_t waso_ms = 0;
    int wake_run = 0;
    int awakenings = 0;
    int turns = 0;

    for (size_t i = 0; i < input->epoch_count; ++i) {
        const nk_epoch_record *epoch = &input->epochs[i];
        int64_t remaining_ms = duration_ms - (int64_t)i * NK_METRICS_EPOCH_MS;
        int64_t length_ms = remaining_ms < NK_METRICS_EPOCH_MS ? remaining_ms : NK_METRICS_EPOCH_MS;

        int known = epoch->acc_cov >= 0.8 && epoch->move_n.has_value;
        if (known) {
            known_ms += length_ms;
        }
        if (failed) {
            continue;
        }

        uint8_t stage = stages->stages[i];
        if (stage > NK_STAGE_DEEP || ((stage != NK_STAGE_UNKNOWN) != known) ||
            (is_sleep(stage) &&
             (!has_interval || (int)i < stages->onset_idx || (int)i > stages->final_sleep_idx)) ||
            (epoch->acc_cov >= 0.8 && epoch->posture.has_value && epoch->posture.value != 0 &&
             epoch->posture.value != 1)) {
            return NK_ERROR_FORMAT;
        }

        if (epoch->acc_cov >= 0.8 && epoch->posture.has_value && epoch->posture.value == 1) {
            ++turns;
        }

        if (stage == NK_STAGE_LIGHT) {
            light_ms += length_ms;
        } else if (stage == NK_STAGE_DEEP) {
            deep_ms += length_ms;
        } else if (stage == NK_STAGE_WAKE) {
            wake_ms += length_ms;
        }

        if (has_interval && (int)i >= stages->onset_idx && (int)i <= stages->final_sleep_idx &&
            stage == NK_STAGE_WAKE) {
            waso_ms += length_ms;
            if (++wake_run == NK_METRICS_AWAKENING_EPOCHS) {
                ++awakenings;
            }
        } else {
            wake_run = 0;
        }
    }

    nk_analysis_metrics result = {.valid_min = quality.valid_ms / NK_METRICS_MINUTE_MS,
                                  .tib_min = known_ms / NK_METRICS_MINUTE_MS,
                                  .unknown_min = (duration_ms - known_ms) / NK_METRICS_MINUTE_MS};

    if (failed) {
        *out_metrics = result;
        return NK_OK;
    }

    int64_t sleep_ms = light_ms + deep_ms;
    result.tst_min = (nk_optional_double){1, sleep_ms / NK_METRICS_MINUTE_MS};

    if (has_interval) {
        result.sol_min = (nk_optional_double){1, (int64_t)stages->onset_idx * NK_METRICS_EPOCH_MS /
                                                     NK_METRICS_MINUTE_MS};
        result.waso_min = (nk_optional_double){1, waso_ms / NK_METRICS_MINUTE_MS};

        status = round_efficiency(sleep_ms, known_ms, &result.se);
        if (status != NK_OK) {
            return status;
        }

        result.deep_min = (nk_optional_double){1, deep_ms / NK_METRICS_MINUTE_MS};
        result.light_min = (nk_optional_double){1, light_ms / NK_METRICS_MINUTE_MS};
        result.wake_min = (nk_optional_double){1, wake_ms / NK_METRICS_MINUTE_MS};
        result.awakenings = (nk_optional_int){1, awakenings};
        result.turns = (nk_optional_int){1, turns};
        result.has_sleep_interval = 1;
        result.onset_ms = input->start_ms + (int64_t)stages->onset_idx * NK_METRICS_EPOCH_MS;

        int64_t final_offset = ((int64_t)stages->final_sleep_idx + 1) * NK_METRICS_EPOCH_MS;
        result.final_wake_ms =
            input->start_ms + (final_offset < duration_ms ? final_offset : duration_ms);
    }

    *out_metrics = result;
    return NK_OK;
}
