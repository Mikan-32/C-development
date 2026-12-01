#include "night_analysis.h"

#include "data_measurement.h"
#include "data_night_result.h"
#include "data_onset_history.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_APP_DAY_MS INT64_C(86400000)

_Static_assert(sizeof(NK_APP_ALGO_VER) <= NK_NIGHT_ALGO_CAPACITY, "Algorithm version is too long");
_Static_assert(NK_ANALYSIS_STAGE_CAPACITY <= NK_NIGHT_STAGE_CAPACITY, "Stage storage is too small");
_Static_assert(NK_SCORE_HISTORY_DAYS == NK_DATA_ONSET_HISTORY_DAYS, "History lengths differ");

static double clock_minutes(int64_t timestamp, int tz_min) {
    /* 先に日単位の余りを取り、UTCミリ秒とタイムゾーン加算のオーバーフローを避ける。 */
    int64_t local = (timestamp % NK_APP_DAY_MS + (int64_t)tz_min * 60000) % NK_APP_DAY_MS;
    if (local < 0) {
        local += NK_APP_DAY_MS;
    }
    return (double)local / 60000.0;
}

static nk_result score_json(const nk_analysis_score_result *score, char *json, size_t capacity) {
    static const char *names[] = {"duration", "latency", "continuity", "efficiency", "regularity"};
    if (!score->score.has_value) {
        json[0] = '\0';
        return NK_OK;
    }
    if (capacity < 3) {
        return NK_ERROR_FORMAT;
    }
    size_t used = 1;
    json[0] = '{';
    for (size_t i = 0; i < NK_SCORE_PART_COUNT; ++i) {
        if (!score->parts[i].has_value) {
            continue;
        }
        double points = score->parts[i].value;
        if (!isfinite(points) || points < 0.0 || points > 100.0) {
            return NK_ERROR_FORMAT;
        }
        /* 計算済みの小数2桁を整数化し、実行環境の小数点表記に依存しないJSONを作る。 */
        int cents = (int)(points * 100.0 + 0.5);
        int count = snprintf(json + used, capacity - used, "%s\"%s\":%d.%02d", used > 1 ? "," : "",
                             names[i], cents / 100, cents % 100);
        if (count < 0 || (size_t)count >= capacity - used) {
            return NK_ERROR_FORMAT;
        }
        used += (size_t)count;
    }
    if (capacity - used < 2) {
        return NK_ERROR_FORMAT;
    }
    json[used++] = '}';
    json[used] = '\0';
    return NK_OK;
}

static nk_result calculate(const nk_data_measurement *measurement,
                           const nk_app_analysis_options *options,
                           const nk_data_onset_day history[NK_DATA_ONSET_HISTORY_DAYS],
                           nk_app_night_analysis *result) {
    nk_analysis_quality_input input = {.start_ms = measurement->start_ms,
                                       .end_ms = measurement->end_ms,
                                       .mic_used = measurement->mic_used,
                                       .end_reason = measurement->end_reason,
                                       .acc_start_failed = options->acc_start_failed,
                                       .analysis_error = options->analysis_error,
                                       .epochs = measurement->epochs,
                                       .epoch_count = measurement->epoch_count};
    nk_result status = nk_analysis_estimate_stages(&input, NULL, &result->stages);
    if (status != NK_OK) {
        return status;
    }
    status = nk_analysis_make_stage_blocks(&result->stages, measurement->start_ms,
                                           measurement->tz_min, &result->stage_blocks);
    if (status != NK_OK) {
        return status;
    }
    status = nk_analysis_calculate_metrics(&input, &result->stages, &result->metrics);
    if (status != NK_OK) {
        return status;
    }
    nk_analysis_score_context context = nk_analysis_score_default_context();
    context.target_sleep_min = measurement->target_sleep_min;
    for (size_t i = 0; i < NK_SCORE_HISTORY_DAYS; ++i) {
        nk_analysis_quality quality = NK_ANALYSIS_QUALITY_FAILED;
        if (strcmp(history[i].quality, "OK") == 0) {
            quality = NK_ANALYSIS_QUALITY_OK;
        } else if (strcmp(history[i].quality, "INSUFFICIENT") == 0) {
            quality = NK_ANALYSIS_QUALITY_INSUFFICIENT;
        }
        context.history[i] = (nk_analysis_score_history_night){
            .quality = quality, .onset_clock_min = history[i].onset_clock_min};
    }
    if (result->metrics.has_sleep_interval) {
        context.onset_clock_min =
            (nk_optional_double){1, clock_minutes(result->metrics.onset_ms, measurement->tz_min)};
    }
    status = nk_analysis_calculate_score(&result->stages.quality, &result->metrics, &context,
                                         &result->score);
    if (status != NK_OK) {
        return status;
    }
    nk_analysis_confidence_context confidence = {
        .placement_ok = strcmp(measurement->placement, "OK") == 0,
        .usable_score_weight = result->score.usable_weight};
    status =
        nk_analysis_evaluate_confidence(&input, &result->stages, &confidence, &result->visibility);
    if (status != NK_OK) {
        return status;
    }
    return nk_analysis_calculate_audio_metrics(&input, &result->stages, &result->audio);
}

static nk_result save_result(nk_data *data, const nk_data_measurement *measurement,
                             const nk_app_analysis_options *options,
                             const nk_app_night_analysis *result) {

    static const char *qualities[] = {"OK", "INSUFFICIENT", "FAILED"};
    static const char *confidences[] = {"", "LOW", "MED", "HIGH"};
    nk_data_night_result record = {.session_id = measurement->session_id,
                                   .algo_ver = NK_APP_ALGO_VER,
                                   .computed_ms = options->computed_ms,
                                   .reasons = result->stages.quality.reasons,
                                   .valid_min = result->metrics.valid_min,
                                   .tib_min = result->metrics.tib_min,
                                   .unknown_min = result->metrics.unknown_min,
                                   .awakenings = result->metrics.awakenings,
                                   .turns = result->metrics.turns,
                                   .score = result->score.score,
                                   .score_reference_only = result->score.reference_only,
                                   .has_sleep_interval = result->metrics.has_sleep_interval,
                                   .onset_ms = result->metrics.onset_ms,
                                   .final_wake_ms = result->metrics.final_wake_ms,
                                   .stage_count = result->stages.stage_count};
    /* 添字は直前の分析APIが返した列挙値。文字列は固定リテラルで各容量に収まる。 */
    strcpy(record.quality, qualities[result->stages.quality.quality]);
    strcpy(record.confidence, confidences[result->visibility.confidence]);
    strcpy(record.stage_confidence, confidences[result->visibility.stage_confidence]);
    record.metrics[NK_NIGHT_TST] = result->metrics.tst_min;
    record.metrics[NK_NIGHT_SOL] = result->metrics.sol_min;
    record.metrics[NK_NIGHT_WASO] = result->metrics.waso_min;
    record.metrics[NK_NIGHT_SE] = result->metrics.se;
    record.metrics[NK_NIGHT_DEEP] = result->metrics.deep_min;
    record.metrics[NK_NIGHT_LIGHT] = result->metrics.light_min;
    record.metrics[NK_NIGHT_WAKE] = result->metrics.wake_min;
    record.metrics[NK_NIGHT_SNORE] = result->audio.snore_min;
    record.metrics[NK_NIGHT_BREATH] = result->audio.breath_bpm;
    memcpy(record.hypnogram, result->stages.stages, record.stage_count);
    nk_result status = score_json(&result->score, record.score_parts, sizeof(record.score_parts));
    return status == NK_OK ? nk_data_night_result_save(data, &record) : status;
}

nk_result nk_app_analyze_night(nk_data *data, int64_t session_id,
                               const nk_app_analysis_options *options,
                               nk_app_night_analysis *out_result) {
    if (data == NULL || session_id <= 0 || options == NULL || out_result == NULL ||
        options->computed_ms < 0 ||
        (options->acc_start_failed != 0 && options->acc_start_failed != 1) ||
        (options->analysis_error != 0 && options->analysis_error != 1)) {
        return NK_ERROR_ARGUMENT;
    }
    nk_data_measurement *measurement = NULL;
    nk_result status = nk_data_measurement_load(data, session_id, &measurement);
    if (status != NK_OK) {
        return status;
    }
    nk_app_night_analysis result = {0};
    if (options->computed_ms < measurement->end_ms) {
        status = NK_ERROR_ARGUMENT;
    } else if (measurement->target_sleep_min < 360 || measurement->target_sleep_min > 540) {
        status = NK_ERROR_FORMAT;
    } else {
        nk_data_onset_day history[NK_DATA_ONSET_HISTORY_DAYS];
        status = nk_data_onset_history_get(data, session_id, NK_APP_ALGO_VER, history);
        if (status == NK_OK) {
            status = calculate(measurement, options, history, &result);
        }
        if (status == NK_OK) {
            status = save_result(data, measurement, options, &result);
        }
    }
    if (status == NK_OK) {
        result.session_id = measurement->session_id;
        result.computed_ms = options->computed_ms;
        result.tz_min = measurement->tz_min;
        memcpy(result.night_date, measurement->night_date, sizeof(result.night_date));
    }
    nk_data_measurement_free(measurement);
    if (status == NK_OK) {
        *out_result = result;
    }
    return status;
}
