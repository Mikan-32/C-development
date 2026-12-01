#include "stage.h"

#include <math.h>

#define NK_STAGE_MIN_BREATH_SAMPLES 6
#define NK_STAGE_EPOCH_MS           INT64_C(30000)
#define NK_STAGE_BLOCK_MS           ((int64_t)NK_ANALYSIS_STAGE_BLOCK_MINUTES * 60000)

nk_analysis_stage_config nk_analysis_stage_default_config(void) {
    return (nk_analysis_stage_config){2.5, 20, 10, 6};
}

static nk_result make_activity(const nk_epoch_record *epochs, size_t count, double *activity) {
    for (size_t i = 0; i < count; ++i) {
        const nk_epoch_record *epoch = &epochs[i];
        if (epoch->acc_cov < 0.8 || !epoch->move_n.has_value) {
            activity[i] = -1.0;
            continue;
        }

        if (epoch->move_n.value < 0 || epoch->move_n.value > 30 ||
            (epoch->posture.has_value && epoch->posture.value != 0 && epoch->posture.value != 1) ||
            (epoch->breath_q.has_value &&
             (!isfinite(epoch->breath_q.value) || epoch->breath_q.value < 0.0 ||
              epoch->breath_q.value > 1.0)) ||
            (epoch->breath_bpm.has_value &&
             (!isfinite(epoch->breath_bpm.value) || epoch->breath_bpm.value <= 0.0))) {
            return NK_ERROR_FORMAT;
        }

        activity[i] =
            epoch->move_n.value + 10.0 * (epoch->posture.has_value ? epoch->posture.value : 0);
    }
    return NK_OK;
}

static void estimate_wake(const double *activity, size_t count, double threshold, uint8_t *stages) {
    static const double weights[] = {0.04, 0.04, 0.06, 0.10, 0.50, 0.14, 0.12};

    for (size_t i = 0; i < count; ++i) {
        if (activity[i] < 0.0) {
            stages[i] = NK_STAGE_UNKNOWN;
            continue;
        }

        double numerator = 0.0;
        double denominator = 0.0;

        for (int k = 0; k < 7; ++k) {
            int j = (int)i + k - 4;
            if (j >= 0 && (size_t)j < count) {
                numerator += weights[k] * (activity[j] >= 0.0 ? activity[j] : 0.0);
                denominator += weights[k];
            }
        }

        stages[i] = numerator / denominator > threshold ? NK_STAGE_WAKE : NK_STAGE_LIGHT;
    }
}

static void smooth_stages(const double *activity, size_t count, uint8_t *stages) {
    for (size_t i = 0; i < count;) {
        if (stages[i] != NK_STAGE_LIGHT) {
            ++i;
            continue;
        }

        size_t start = i;
        while (i < count && stages[i] == NK_STAGE_LIGHT) {
            ++i;
        }

        if (i - start < 3 && start > 0 && i < count && stages[start - 1] == NK_STAGE_WAKE &&
            stages[i] == NK_STAGE_WAKE) {
            for (size_t j = start; j < i; ++j) {
                stages[j] = NK_STAGE_WAKE;
            }
        }
    }

    for (size_t i = 1; i + 1 < count; ++i) {
        if (stages[i] == NK_STAGE_WAKE && stages[i - 1] == NK_STAGE_LIGHT &&
            stages[i + 1] == NK_STAGE_LIGHT && activity[i] >= 0.0 && activity[i] <= 3.0) {
            stages[i] = NK_STAGE_LIGHT;
        }
    }
}

static void estimate_deep(const nk_epoch_record *epochs, const double *activity, size_t count,
                          const nk_analysis_stage_config *config, uint8_t *stages) {
    uint8_t candidates[NK_ANALYSIS_STAGE_CAPACITY] = {0};

    for (size_t i = 0; i < count; ++i) {
        if (stages[i] != NK_STAGE_LIGHT) {
            continue;
        }

        size_t lo = i > config->deep_half_window ? i - config->deep_half_window : 0;
        size_t hi = i + config->deep_half_window + 1;
        if (hi > count) {
            hi = count;
        }

        int quiet = 1;
        size_t samples = 0;
        double mean = 0.0;
        double m2 = 0.0;

        for (size_t j = lo; j < hi; ++j) {
            if (activity[j] < 0.0 || activity[j] > 1.0) {
                quiet = 0;
                break;
            }

            if (epochs[j].breath_q.has_value && epochs[j].breath_q.value >= 0.6 &&
                epochs[j].breath_bpm.has_value) {
                ++samples;
                double delta = epochs[j].breath_bpm.value - mean;
                mean += delta / (double)samples;
                m2 += delta * (epochs[j].breath_bpm.value - mean);
            }
        }

        /* 参照実装と同じく、呼吸が6点以上ある窓で変動係数を調べる。 */
        if (quiet &&
            (samples < NK_STAGE_MIN_BREATH_SAMPLES || sqrt(m2 / (double)samples) / mean < 0.1)) {
            candidates[i] = 1;
        }
    }

    for (size_t i = 0; i < count;) {
        if (!candidates[i]) {
            ++i;
            continue;
        }

        size_t start = i;
        while (i < count && candidates[i]) {
            ++i;
        }

        if (i - start >= config->deep_min_run) {
            for (size_t j = start; j < i; ++j) {
                stages[j] = NK_STAGE_DEEP;
            }
        }
    }
}

nk_result nk_analysis_estimate_stages(const nk_analysis_quality_input *input,
                                      const nk_analysis_stage_config *config,
                                      nk_analysis_stage_result *out_result) {
    nk_analysis_stage_config defaults = nk_analysis_stage_default_config();
    if (config == NULL) {
        config = &defaults;
    }

    if (out_result == NULL || !isfinite(config->wake_threshold) || config->wake_threshold < 0.0 ||
        config->wake_threshold > 40.0 || config->onset_epochs == 0 ||
        config->onset_epochs > NK_ANALYSIS_STAGE_CAPACITY ||
        config->deep_half_window > NK_ANALYSIS_STAGE_CAPACITY || config->deep_min_run == 0 ||
        config->deep_min_run > NK_ANALYSIS_STAGE_CAPACITY) {
        return NK_ERROR_ARGUMENT;
    }

    nk_analysis_quality_result quality;
    nk_result status = nk_analysis_judge_quality(input, &quality);
    if (status != NK_OK) {
        return status;
    }

    nk_analysis_stage_result result = {.quality = quality, .onset_idx = -1, .final_sleep_idx = -1};

    if (quality.quality == NK_ANALYSIS_QUALITY_FAILED) {
        *out_result = result;
        return NK_OK;
    }

    size_t count = input->epoch_count;
    double activity[NK_ANALYSIS_STAGE_CAPACITY];
    status = make_activity(input->epochs, count, activity);
    if (status != NK_OK) {
        return status;
    }

    result.stage_count = count;
    estimate_wake(activity, count, config->wake_threshold, result.stages);
    smooth_stages(activity, count, result.stages);

    size_t run = 0;
    for (size_t i = 0; i < count; ++i) {
        run = result.stages[i] == NK_STAGE_LIGHT ? run + 1 : 0;
        if (run >= config->onset_epochs) {
            result.onset_idx = (int)(i + 1 - run);
            break;
        }
    }

    if (result.onset_idx < 0) {
        for (size_t i = 0; i < count; ++i) {
            if (result.stages[i] != NK_STAGE_UNKNOWN) {
                result.stages[i] = NK_STAGE_WAKE;
            }
        }
    } else {
        for (size_t i = count; i > 0; --i) {
            if (result.stages[i - 1] == NK_STAGE_LIGHT) {
                result.final_sleep_idx = (int)(i - 1);
                break;
            }
        }

        for (size_t i = 0; i < count; ++i) {
            if (result.stages[i] == NK_STAGE_LIGHT &&
                ((int)i < result.onset_idx || (int)i > result.final_sleep_idx)) {
                result.stages[i] = NK_STAGE_WAKE;
            }
        }

        estimate_deep(input->epochs, activity, count, config, result.stages);
    }

    *out_result = result;
    return NK_OK;
}

static int block_stage(const uint8_t *stages, size_t start, size_t end, int merge_sleep) {
    size_t counts[NK_STAGE_DEEP + 1] = {0};
    for (size_t i = start; i < end; ++i) {
        ++counts[merge_sleep && stages[i] == NK_STAGE_DEEP ? NK_STAGE_LIGHT : stages[i]];
    }
    if (counts[NK_STAGE_UNKNOWN] * 2 >= end - start) {
        return NK_STAGE_UNKNOWN;
    }
    /* 同じ数なら覚醒→浅い→深いの順に選び、深い眠りを多く見せない。 */
    int best = NK_STAGE_WAKE;
    for (int stage = NK_STAGE_LIGHT; stage <= NK_STAGE_DEEP; ++stage) {
        if (counts[stage] > counts[best]) {
            best = stage;
        }
    }
    return best;
}

nk_result nk_analysis_make_stage_blocks(const nk_analysis_stage_result *stages, int64_t start_ms,
                                        int tz_min, nk_analysis_stage_blocks *out_blocks) {
    if (stages == NULL || out_blocks == NULL || stages->stage_count > NK_ANALYSIS_STAGE_CAPACITY) {
        return NK_ERROR_ARGUMENT;
    }
    size_t count = stages->stage_count;
    for (size_t i = 0; i < count; ++i) {
        if (stages->stages[i] > NK_STAGE_DEEP) {
            return NK_ERROR_FORMAT;
        }
    }

    /* 先に区切りの長さで余りを取り、UTCミリ秒とタイムゾーンの加算のオーバーフローを避ける。 */
    int64_t offset = (start_ms % NK_STAGE_BLOCK_MS + (int64_t)tz_min * 60000 % NK_STAGE_BLOCK_MS) %
                     NK_STAGE_BLOCK_MS;
    if (offset < 0) {
        offset += NK_STAGE_BLOCK_MS;
    }
    int merge_sleep = stages->quality.quality == NK_ANALYSIS_QUALITY_INSUFFICIENT;

    nk_analysis_stage_blocks result = {0};
    for (size_t start = 0; start < count;) {
        int64_t block = (offset + (int64_t)start * NK_STAGE_EPOCH_MS) / NK_STAGE_BLOCK_MS;
        size_t end = start + 1;
        while (end < count &&
               (offset + (int64_t)end * NK_STAGE_EPOCH_MS) / NK_STAGE_BLOCK_MS == block) {
            ++end;
        }

        int stage = block_stage(stages->stages, start, end, merge_sleep);
        if (result.count > 0 && result.blocks[result.count - 1].stage == stage) {
            result.blocks[result.count - 1].end_idx = (int)end;
        } else if (result.count < NK_ANALYSIS_STAGE_BLOCK_CAPACITY) {
            result.blocks[result.count++] = (nk_analysis_stage_block){(int)start, (int)end, stage};
        } else {
            return NK_ERROR_FORMAT;
        }
        start = end;
    }

    *out_blocks = result;
    return NK_OK;
}
