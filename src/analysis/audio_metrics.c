#include "audio_metrics.h"

#include "confidence.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int compare_values(const void *left, const void *right) {
    double a = *(const double *)left;
    double b = *(const double *)right;
    return (a > b) - (a < b);
}

static nk_result round_metric(double value, nk_optional_double *out_value) {
    /* 参照実装と同じ小数1桁への丸めにする。 */
    char text[32];
    int count = snprintf(text, sizeof(text), "%.1f", value);
    if (count < 0 || (size_t)count >= sizeof(text)) {
        return NK_ERROR_FORMAT;
    }
    char *end;
    double rounded = strtod(text, &end);
    if (*end != '\0' || !isfinite(rounded)) {
        return NK_ERROR_FORMAT;
    }
    *out_value = (nk_optional_double){1, rounded};
    return NK_OK;
}

nk_result nk_analysis_calculate_audio_metrics(const nk_analysis_quality_input *input,
                                              const nk_analysis_stage_result *stages,
                                              nk_analysis_audio_metrics *out_metrics) {
    if (out_metrics == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_analysis_confidence_result visibility;
    nk_result status = nk_analysis_evaluate_confidence(input, stages, NULL, &visibility);
    if (status != NK_OK) {
        return status;
    }

    nk_analysis_audio_metrics result = {0};
    if (visibility.show_snore) {
        int seconds = 0;
        for (size_t i = 0; i < input->epoch_count; ++i) {
            const nk_epoch_record *epoch = &input->epochs[i];
            if (epoch->mic_cov < 0.8 || !epoch->snore_s.has_value) {
                continue;
            }
            if (epoch->snore_s.value < 0 || epoch->snore_s.value > 30) {
                return NK_ERROR_FORMAT;
            }
            seconds += epoch->snore_s.value;
        }
        status = round_metric(seconds / 60.0, &result.snore_min);
        if (status != NK_OK) {
            return status;
        }
    }

    if (visibility.show_breath) {
        double values[NK_ANALYSIS_STAGE_CAPACITY];
        size_t count = 0;
        for (size_t i = 0; i < input->epoch_count; ++i) {
            const nk_epoch_record *epoch = &input->epochs[i];
            uint8_t stage = stages->stages[i];
            if ((stage == NK_STAGE_LIGHT || stage == NK_STAGE_DEEP) && epoch->breath_q.has_value &&
                epoch->breath_q.value >= 0.6 && epoch->breath_bpm.has_value) {
                values[count++] = epoch->breath_bpm.value;
            }
        }
        if (count == 0) {
            return NK_ERROR_FORMAT;
        }
        qsort(values, count, sizeof(values[0]), compare_values);
        double median =
            count % 2 ? values[count / 2] : values[count / 2 - 1] / 2.0 + values[count / 2] / 2.0;
        status = round_metric(median, &result.breath_bpm);
        if (status != NK_OK) {
            return status;
        }
    }

    *out_metrics = result;
    return NK_OK;
}
