#include "feedback_inputs.h"

#include "audio_metrics.h"
#include "night_analysis.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(NK_DATA_NIGHT_HISTORY_CAPACITY == NK_FB_NIGHT_CAPACITY, "History lengths differ");
_Static_assert(NK_NIGHT_STAGE_CAPACITY == NK_ANALYSIS_STAGE_CAPACITY, "Stage capacities differ");

static int boolean(int value) {
    return value == 0 || value == 1;
}

static int valid_options(const nk_app_feedback_options *options) {
    if (options == NULL) {
        return 1;
    }
    if (options->source_count > NK_FB_NIGHT_CAPACITY ||
        (options->source_count && options->sources == NULL) ||
        (options->sound_count && options->sounds == NULL)) {
        return 0;
    }
    for (size_t i = 0; i < options->source_count; ++i) {
        const nk_app_feedback_source *source = &options->sources[i];
        if (source->session_id <= 0 || !boolean(source->noise_events_complete) ||
            !boolean(source->sound_events_complete) || !boolean(source->alarm_events_complete)) {
            return 0;
        }
        for (size_t j = 0; j < i; ++j) {
            if (source->session_id == options->sources[j].session_id) {
                return 0;
            }
        }
    }
    for (size_t i = 0; i < options->sound_count; ++i) {
        const nk_app_sound_label *sound = &options->sounds[i];
        if (sound->sound_id < 0 || sound->name == NULL || sound->name[0] == '\0' ||
            strlen(sound->name) >= NK_APP_SOUND_NAME_CAPACITY) {
            return 0;
        }
        for (size_t j = 0; j < i; ++j) {
            if (sound->sound_id == options->sounds[j].sound_id) {
                return 0;
            }
        }
    }
    return 1;
}

static int equal_number(double a, double b) {
    /* 分単位の浮動小数点保存に伴う誤差だけを許容する。 */
    return isfinite(a) && isfinite(b) && fabs(a - b) <= 1e-7;
}

static int equal_double(nk_optional_double a, nk_optional_double b) {
    return boolean(a.has_value) && a.has_value == b.has_value &&
           (!a.has_value || equal_number(a.value, b.value));
}

static int equal_int(nk_optional_int a, nk_optional_int b) {
    return boolean(a.has_value) && a.has_value == b.has_value &&
           (!a.has_value || a.value == b.value);
}

static nk_result verify_analysis(const nk_data_night_result *record,
                                 const nk_analysis_quality_input *input,
                                 nk_analysis_stage_result *stages) {
    if (memchr(record->algo_ver, '\0', sizeof(record->algo_ver)) == NULL ||
        strcmp(record->algo_ver, NK_APP_ALGO_VER) != 0 ||
        memchr(record->quality, '\0', sizeof(record->quality)) == NULL) {
        return NK_ERROR_FORMAT;
    }
    nk_result result = nk_analysis_estimate_stages(input, NULL, stages);
    if (result != NK_OK) {
        return result;
    }
    static const char *qualities[] = {"OK", "INSUFFICIENT", "FAILED"};
    if (strcmp(record->quality, qualities[stages->quality.quality]) != 0 ||
        record->reasons != stages->quality.reasons || record->stage_count != stages->stage_count ||
        memcmp(record->hypnogram, stages->stages, stages->stage_count) != 0) {
        return NK_ERROR_FORMAT;
    }
    nk_analysis_metrics metrics;
    nk_analysis_audio_metrics audio;
    result = nk_analysis_calculate_metrics(input, stages, &metrics);
    if (result != NK_OK) {
        return result;
    }
    result = nk_analysis_calculate_audio_metrics(input, stages, &audio);
    if (result != NK_OK) {
        return result;
    }
    if (!equal_number(record->valid_min, metrics.valid_min) ||
        !equal_number(record->tib_min, metrics.tib_min) ||
        !equal_number(record->unknown_min, metrics.unknown_min) ||
        !equal_int(record->awakenings, metrics.awakenings) ||
        !equal_int(record->turns, metrics.turns) ||
        record->has_sleep_interval != metrics.has_sleep_interval ||
        (metrics.has_sleep_interval && (record->onset_ms != metrics.onset_ms ||
                                        record->final_wake_ms != metrics.final_wake_ms))) {
        return NK_ERROR_FORMAT;
    }
    nk_optional_double values[NK_NIGHT_METRIC_COUNT] = {
        metrics.tst_min,   metrics.sol_min,  metrics.waso_min, metrics.se,      metrics.deep_min,
        metrics.light_min, metrics.wake_min, audio.snore_min,  audio.breath_bpm};
    for (size_t i = 0; i < NK_NIGHT_METRIC_COUNT; ++i) {
        if (!equal_double(record->metrics[i], values[i])) {
            return NK_ERROR_FORMAT;
        }
    }
    if (!boolean(record->score.has_value) || !boolean(record->score_reference_only) ||
        (record->score.has_value &&
         (record->score.value < 0 || record->score.value > 100 ||
          stages->quality.quality == NK_ANALYSIS_QUALITY_FAILED ||
          (record->reasons & NK_ANALYSIS_Q07) ||
          record->score_reference_only !=
              (stages->quality.quality == NK_ANALYSIS_QUALITY_INSUFFICIENT))) ||
        (!record->score.has_value && record->score_reference_only)) {
        return NK_ERROR_FORMAT;
    }
    return NK_OK;
}

static nk_result observe(const nk_data_history_night *night, const nk_app_feedback_options *options,
                         nk_feedback_observation *out) {
    const nk_data_measurement *measurement = night->measurement;
    if (measurement == NULL || measurement->session_id <= 0 ||
        night->result.session_id != measurement->session_id ||
        night->result.computed_ms < measurement->end_ms ||
        measurement->epoch_count > NK_ANALYSIS_STAGE_CAPACITY ||
        (measurement->epoch_count && measurement->epochs == NULL) ||
        measurement->event_count > NK_DATA_MEASUREMENT_MAX_EVENTS ||
        (measurement->event_count && measurement->events == NULL) ||
        !boolean(measurement->mic_used) || !boolean(measurement->light_used) ||
        !boolean(measurement->has_alarm_ms) || measurement->tz_min < -840 ||
        measurement->tz_min > 840 || (measurement->has_alarm_ms && measurement->alarm_ms < 0)) {
        return NK_ERROR_FORMAT;
    }
    nk_analysis_quality_input input = {
        .start_ms = measurement->start_ms,
        .end_ms = measurement->end_ms,
        .mic_used = measurement->mic_used,
        .end_reason = measurement->end_reason,
        .acc_start_failed = (night->result.reasons & NK_ANALYSIS_Q02) != 0,
        .analysis_error = (night->result.reasons & NK_ANALYSIS_Q11) != 0,
        .epochs = measurement->epochs,
        .epoch_count = measurement->epoch_count};
    nk_analysis_stage_result stages;
    nk_result result = verify_analysis(&night->result, &input, &stages);
    if (result != NK_OK) {
        return result;
    }
    nk_feedback_observation_input request = {.measurement = &input,
                                             .stages = &stages,
                                             .events = measurement->events,
                                             .event_count = measurement->event_count,
                                             .session_id = measurement->session_id,
                                             .days_ago = night->days_ago,
                                             .tz_min = measurement->tz_min,
                                             .light_used = measurement->light_used,
                                             .has_alarm_ms = measurement->has_alarm_ms,
                                             .alarm_ms = measurement->alarm_ms,
                                             .score = night->result.score};
    if (options != NULL) {
        for (size_t i = 0; i < options->source_count; ++i) {
            const nk_app_feedback_source *source = &options->sources[i];
            if (source->session_id == measurement->session_id) {
                request.noise_events_complete = source->noise_events_complete;
                request.sound_events_complete = source->sound_events_complete;
                request.alarm_events_complete = source->alarm_events_complete;
                break;
            }
        }
    }
    return nk_feedback_observe_night(&request, out);
}

void nk_app_feedback_inputs_free(nk_app_feedback_inputs *inputs) {
    free(inputs);
}

nk_result nk_app_build_feedback_inputs(const nk_data_night_history *history,
                                       const nk_app_feedback_options *options,
                                       nk_app_feedback_inputs **out_inputs) {
    if (history == NULL || out_inputs == NULL || *out_inputs != NULL || !valid_options(options)) {
        return NK_ERROR_ARGUMENT;
    }
    if (history->anchor_session_id <= 0 || history->night_count > NK_FB_NIGHT_CAPACITY ||
        history->recorded_nights < 0 || (size_t)history->recorded_nights < history->night_count) {
        return NK_ERROR_FORMAT;
    }
    nk_app_feedback_inputs *inputs = calloc(1, sizeof(*inputs));
    if (inputs == NULL) {
        return NK_ERROR_MEMORY;
    }
    inputs->recorded_nights = history->recorded_nights;
    inputs->night_count = history->night_count;
    nk_result result = NK_OK;
    for (size_t i = 0; i < history->night_count; ++i) {
        const nk_data_history_night *night = &history->nights[i];
        if (night->days_ago < 0 || (i && night->days_ago <= history->nights[i - 1].days_ago)) {
            result = NK_ERROR_FORMAT;
            break;
        }
        nk_feedback_observation observation;
        result = observe(night, options, &observation);
        if (result != NK_OK) {
            break;
        }
        inputs->nights[i] = observation.night;
        inputs->details[i] = observation.detail;
        inputs->sound_ids[i] = observation.sound_id;
        if (options != NULL && observation.sound_id.has_value) {
            for (size_t j = 0; j < options->sound_count; ++j) {
                if (options->sounds[j].sound_id == observation.sound_id.value) {
                    /* valid_optionsで容量を確認済み。出力自身が文字列を所有する。 */
                    strcpy(inputs->sound_names[i], options->sounds[j].name);
                    inputs->details[i].sound_name = inputs->sound_names[i];
                    break;
                }
            }
        }
    }
    if (result != NK_OK) {
        nk_app_feedback_inputs_free(inputs);
        return result;
    }
    *out_inputs = inputs;
    return NK_OK;
}
