#include "confidence.h"

#include <math.h>

#define NK_CONFIDENCE_EPOCH_MS INT64_C(30000)

nk_result nk_analysis_evaluate_confidence(const nk_analysis_quality_input *input,
                                          const nk_analysis_stage_result *stages,
                                          const nk_analysis_confidence_context *context,
                                          nk_analysis_confidence_result *out_result) {
    nk_analysis_confidence_context defaults = {0};
    if (context == NULL) {
        context = &defaults;
    }

    if (out_result == NULL || (context->placement_ok != 0 && context->placement_ok != 1) ||
        context->usable_score_weight < 0 || context->usable_score_weight > 100) {
        return NK_ERROR_ARGUMENT;
    }

    nk_analysis_metrics metrics;
    nk_result status = nk_analysis_calculate_metrics(input, stages, &metrics);
    if (status != NK_OK) {
        return status;
    }

    nk_analysis_confidence_result result = {0};
    if (stages->quality.quality == NK_ANALYSIS_QUALITY_FAILED) {
        *out_result = result;
        return NK_OK;
    }

    result.show_metrics = 1;
    if (!metrics.has_sleep_interval) {
        result.confidence = NK_CONFIDENCE_LOW;
        *out_result = result;
        return NK_OK;
    }

    int offbed = 0;
    size_t mic_count = 0;
    size_t sleep_count = 0;
    size_t breath_count = 0;
    int64_t duration_ms = input->end_ms - input->start_ms;
    int64_t sleep_ms = 0;
    int64_t deep_ms = 0;

    for (size_t i = 0; i < input->epoch_count; ++i) {
        const nk_epoch_record *epoch = &input->epochs[i];

        if (epoch->acc_cov >= 0.8 && (epoch->flags & NK_EPF_OFFBED)) {
            offbed = 1;
        }

        if (input->mic_used) {
            if (!isfinite(epoch->mic_cov) || epoch->mic_cov < 0.0 || epoch->mic_cov > 1.0) {
                return NK_ERROR_FORMAT;
            }
            if (epoch->mic_cov >= 0.8) {
                ++mic_count;
            }
        }

        uint8_t stage = stages->stages[i];
        if (stage != NK_STAGE_LIGHT && stage != NK_STAGE_DEEP) {
            continue;
        }

        ++sleep_count;
        int64_t remaining_ms = duration_ms - (int64_t)i * NK_CONFIDENCE_EPOCH_MS;
        int64_t length_ms =
            remaining_ms < NK_CONFIDENCE_EPOCH_MS ? remaining_ms : NK_CONFIDENCE_EPOCH_MS;
        sleep_ms += length_ms;
        if (stage == NK_STAGE_DEEP) {
            deep_ms += length_ms;
        }

        if ((epoch->breath_q.has_value &&
             (!isfinite(epoch->breath_q.value) || epoch->breath_q.value < 0.0 ||
              epoch->breath_q.value > 1.0)) ||
            (epoch->breath_bpm.has_value &&
             (!isfinite(epoch->breath_bpm.value) || epoch->breath_bpm.value <= 0.0))) {
            return NK_ERROR_FORMAT;
        }

        if (epoch->breath_q.has_value && epoch->breath_q.value >= 0.6 &&
            epoch->breath_bpm.has_value) {
            ++breath_count;
        }
    }

    int quality_ok = stages->quality.quality == NK_ANALYSIS_QUALITY_OK;

    if (!quality_ok) {
        result.confidence = NK_CONFIDENCE_LOW;
    } else if (stages->quality.valid_ms * 10 >= duration_ms * 9 && context->placement_ok &&
               !offbed) {
        result.confidence = NK_CONFIDENCE_HIGH;
    } else {
        result.confidence = NK_CONFIDENCE_MED;
    }

    result.stage_confidence =
        result.confidence == NK_CONFIDENCE_LOW ? NK_CONFIDENCE_LOW : NK_CONFIDENCE_MED;

    if (deep_ms * 100 > sleep_ms * 35) {
        result.stage_confidence = NK_CONFIDENCE_LOW;
    }

    result.show_stages = 1;
    result.show_stage_breakdown = quality_ok;
    result.show_score =
        context->usable_score_weight >= 70 && !(stages->quality.reasons & NK_ANALYSIS_Q07);
    result.score_reference_only = result.show_score && !quality_ok;
    result.show_snore = input->mic_used && mic_count * 10 >= input->epoch_count * 7;
    result.show_breath = sleep_count != 0 && breath_count * 2 >= sleep_count;

    *out_result = result;
    return NK_OK;
}
