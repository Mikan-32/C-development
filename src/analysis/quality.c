#include "quality.h"

#include <math.h>

#define NK_ANALYSIS_EPOCH_MS      INT64_C(30000)
#define NK_ANALYSIS_MAX_EPOCHS    1680
#define NK_ANALYSIS_MIN_VALID_MS  INT64_C(1800000)
#define NK_ANALYSIS_FULL_VALID_MS INT64_C(10800000)

nk_result nk_analysis_judge_quality(const nk_analysis_quality_input *input,
                                    nk_analysis_quality_result *out_result) {
    if (input == NULL || out_result == NULL || input->start_ms < 0 ||
        input->end_ms < input->start_ms || (input->epoch_count != 0 && input->epochs == NULL)) {
        return NK_ERROR_ARGUMENT;
    }

    int64_t duration_ms = input->end_ms - input->start_ms;
    int64_t expected_count =
        duration_ms / NK_ANALYSIS_EPOCH_MS + (duration_ms % NK_ANALYSIS_EPOCH_MS != 0);
    if (input->epoch_count > NK_ANALYSIS_MAX_EPOCHS ||
        (int64_t)input->epoch_count != expected_count) {
        return NK_ERROR_FORMAT;
    }

    nk_analysis_quality_result result = {.quality = NK_ANALYSIS_QUALITY_OK};
    size_t valid_count = 0;
    size_t offbed_count = 0;
    size_t gap_run = 0;

    if (!input->mic_used) {
        result.reasons |= NK_ANALYSIS_Q01;
    }
    if (input->end_reason == NK_SESSION_END_BATTERY_LOW) {
        result.reasons |= NK_ANALYSIS_Q09;
    }

    for (size_t i = 0; i < input->epoch_count; ++i) {
        const nk_epoch_record *epoch = &input->epochs[i];
        if (epoch->idx != (int)i || !isfinite(epoch->acc_cov) || epoch->acc_cov < 0.0 ||
            epoch->acc_cov > 1.0) {
            return NK_ERROR_FORMAT;
        }

        if (epoch->flags & NK_EPF_MIC_BUSY) {
            result.reasons |= NK_ANALYSIS_Q08;
        }

        if (epoch->acc_cov < 0.8) {
            if (++gap_run >= 2) {
                result.reasons |= NK_ANALYSIS_Q04;
            }
            continue;
        }

        gap_run = 0;
        ++valid_count;
        if (epoch->flags & NK_EPF_OFFBED) {
            ++offbed_count;
        }

        int64_t remaining_ms = duration_ms - (int64_t)i * NK_ANALYSIS_EPOCH_MS;
        result.valid_ms +=
            remaining_ms < NK_ANALYSIS_EPOCH_MS ? remaining_ms : NK_ANALYSIS_EPOCH_MS;
    }

    if (input->acc_start_failed) {
        result.quality = NK_ANALYSIS_QUALITY_FAILED;
        result.reasons |= NK_ANALYSIS_Q02;
    } else if (input->analysis_error) {
        result.quality = NK_ANALYSIS_QUALITY_FAILED;
        result.reasons |= NK_ANALYSIS_Q11;
    } else if (result.valid_ms < NK_ANALYSIS_MIN_VALID_MS) {
        result.quality = NK_ANALYSIS_QUALITY_FAILED;
        result.reasons |= NK_ANALYSIS_Q03;
    } else {
        if (result.valid_ms < NK_ANALYSIS_FULL_VALID_MS) {
            result.reasons |= NK_ANALYSIS_Q06;
        }
        if (result.valid_ms * 10 < duration_ms * 7) {
            result.reasons |= NK_ANALYSIS_Q05;
        }
        if (offbed_count * 10 > valid_count * 3) {
            result.reasons |= NK_ANALYSIS_Q07;
        }
        if (result.reasons & (NK_ANALYSIS_Q05 | NK_ANALYSIS_Q06 | NK_ANALYSIS_Q07)) {
            result.quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
        }
    }

    *out_result = result;
    return NK_OK;
}
