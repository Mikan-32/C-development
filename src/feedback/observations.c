#include "observations.h"

#include "audio_metrics.h"
#include "metrics.h"

#include <limits.h>
#include <math.h>

#define NK_FB_EPOCH_MS  INT64_C(30000)
#define NK_FB_MINUTE_MS INT64_C(60000)
#define NK_FB_DAY_MS    INT64_C(86400000)

static double local_clock(int64_t timestamp, int tz_min) {
    double minutes = (timestamp % NK_FB_DAY_MS) / 60000.0 + tz_min;
    minutes = fmod(minutes, 1440.0);
    return minutes < 0.0 ? minutes + 1440.0 : minutes;
}

static int weekend(int64_t timestamp, int tz_min) {
    int64_t day = timestamp / NK_FB_DAY_MS;
    int64_t remainder = timestamp % NK_FB_DAY_MS + (int64_t)tz_min * NK_FB_MINUTE_MS;
    if (remainder < 0) {
        --day;
    } else if (remainder >= NK_FB_DAY_MS) {
        ++day;
    }
    int weekday = (int)((day + 4) % 7);
    return weekday == 0 || weekday == 6;
}

static int integer_value(nk_optional_double value) {
    return !value.has_value || (isfinite(value.value) && value.value >= 0.0 &&
                                value.value <= INT_MAX && floor(value.value) == value.value);
}

static nk_result validate_records(const nk_feedback_observation_input *input) {
    const nk_analysis_quality_input *measurement = input->measurement;
    for (size_t i = 0; i < measurement->epoch_count; ++i) {
        const nk_epoch_record *epoch = &measurement->epochs[i];
        if (epoch->session_id != input->session_id ||
            (input->light_used && epoch->lux.has_value &&
             (!isfinite(epoch->lux.value) || epoch->lux.value < 0.0))) {
            return NK_ERROR_FORMAT;
        }
    }
    for (size_t i = 0; i < input->event_count; ++i) {
        const nk_event_record *event = &input->events[i];
        if (event->session_id != input->session_id || event->type < NK_EVENT_TURN ||
            event->type > NK_EVENT_USER || event->t_ms < measurement->start_ms ||
            event->t_ms > measurement->end_ms || event->dur_ms < 0 ||
            (i > 0 && event->t_ms < input->events[i - 1].t_ms) ||
            (event->value.has_value && !isfinite(event->value.value))) {
            return NK_ERROR_FORMAT;
        }
        if ((event->type == NK_EVENT_ALARM || event->type == NK_EVENT_SOUND_START ||
             event->type == NK_EVENT_SOUND_STOP) &&
            !integer_value(event->value)) {
            return NK_ERROR_FORMAT;
        }
    }
    return NK_OK;
}

static int is_sleep(uint8_t stage) {
    return stage == NK_STAGE_LIGHT || stage == NK_STAGE_DEEP;
}

static int noise_awakenings(const nk_feedback_observation_input *input) {
    const nk_analysis_stage_result *stages = input->stages;
    size_t event_index = 0;
    int64_t latest_noise = 0;
    int has_noise = 0;
    int count = 0;
    size_t i = (size_t)stages->onset_idx + 1;

    while (i <= (size_t)stages->final_sleep_idx) {
        if (stages->stages[i] != NK_STAGE_WAKE) {
            ++i;
            continue;
        }
        size_t start = i;
        while (i <= (size_t)stages->final_sleep_idx && stages->stages[i] == NK_STAGE_WAKE) {
            ++i;
        }
        if (i - start < 4 || !is_sleep(stages->stages[start - 1])) {
            continue;
        }

        int64_t wake_ms = input->measurement->start_ms + (int64_t)start * NK_FB_EPOCH_MS;
        while (event_index < input->event_count && input->events[event_index].t_ms <= wake_ms) {
            const nk_event_record *event = &input->events[event_index++];
            if (event->type == NK_EVENT_NOISE) {
                latest_noise = event->t_ms;
                has_noise = 1;
            }
        }
        if (has_noise && wake_ms - latest_noise <= 2 * NK_FB_MINUTE_MS) {
            ++count;
        }
    }
    return count;
}

static void observe_sound(const nk_feedback_observation_input *input, int64_t onset_ms,
                          nk_feedback_observation *result) {
    int heard = 0;
    for (size_t i = 0; i < input->measurement->epoch_count; ++i) {
        int64_t start_ms = input->measurement->start_ms + (int64_t)i * NK_FB_EPOCH_MS;
        if (start_ms >= onset_ms) {
            break;
        }
        heard |= (input->measurement->epochs[i].flags & NK_EPF_SOUND_ON) != 0;
    }
    for (size_t i = 0; i < input->event_count; ++i) {
        const nk_event_record *event = &input->events[i];
        if (event->t_ms > onset_ms) {
            break;
        }
        if (event->type == NK_EVENT_SOUND_START || event->type == NK_EVENT_SOUND_STOP) {
            heard = 1;
            if (event->value.has_value) {
                result->sound_id = (nk_optional_int){1, (int)event->value.value};
            }
        }
    }
    if (heard || input->sound_events_complete) {
        result->night.sound = (nk_optional_int){1, heard};
    }
}

static void observe_alarm(const nk_feedback_observation_input *input,
                          nk_feedback_observation *result) {
    if (!input->alarm_events_complete) {
        return;
    }
    int maximum = 0;
    for (size_t i = 0; i < input->event_count; ++i) {
        const nk_event_record *event = &input->events[i];
        if (event->type == NK_EVENT_ALARM) {
            if (!event->value.has_value) {
                return;
            }
            if (event->value.value > maximum) {
                maximum = (int)event->value.value;
            }
        }
    }
    result->night.snoozes = (nk_optional_int){1, maximum};
}

static void observe_light(const nk_feedback_observation_input *input, int64_t wake_ms,
                          nk_feedback_observation *result) {
    if (!input->light_used) {
        return;
    }
    int count = 0;
    double minimum = 0.0, rise = 0.0;
    int64_t duration = input->measurement->end_ms - input->measurement->start_ms;

    for (size_t i = 0; i < input->measurement->epoch_count; ++i) {
        const nk_epoch_record *epoch = &input->measurement->epochs[i];
        int64_t offset = (int64_t)(i + 1) * NK_FB_EPOCH_MS;
        int64_t time = input->measurement->start_ms + (offset < duration ? offset : duration);
        if (time > wake_ms || wake_ms - time > 20 * NK_FB_MINUTE_MS || !epoch->lux.has_value) {
            continue;
        }
        if (count != 0) {
            double difference = epoch->lux.value - minimum;
            if (difference > rise) {
                rise = difference;
            }
            if (difference >= 10.0 && !result->detail.light_clock_min.has_value) {
                result->detail.light_clock_min =
                    (nk_optional_double){1, local_clock(time, input->tz_min)};
            }
        }
        if (count == 0 || epoch->lux.value < minimum) {
            minimum = epoch->lux.value;
        }
        ++count;
    }
    if (count >= 2) {
        result->night.light_rise_lx = (nk_optional_double){1, rise};
    }
}

nk_result nk_feedback_observe_night(const nk_feedback_observation_input *input,
                                    nk_feedback_observation *out_observation) {
    if (input == NULL || out_observation == NULL || input->session_id <= 0 || input->days_ago < 0 ||
        input->tz_min < -840 || input->tz_min > 840 ||
        (input->event_count != 0 && input->events == NULL) ||
        (input->light_used != 0 && input->light_used != 1) ||
        (input->noise_events_complete != 0 && input->noise_events_complete != 1) ||
        (input->sound_events_complete != 0 && input->sound_events_complete != 1) ||
        (input->alarm_events_complete != 0 && input->alarm_events_complete != 1) ||
        (input->has_alarm_ms != 0 && input->has_alarm_ms != 1) ||
        (input->has_alarm_ms && input->alarm_ms < 0) ||
        (input->score.has_value && (input->score.value < 0 || input->score.value > 100))) {
        return NK_ERROR_ARGUMENT;
    }

    nk_analysis_metrics metrics;
    nk_result status = nk_analysis_calculate_metrics(input->measurement, input->stages, &metrics);
    if (status != NK_OK) {
        return status;
    }
    status = validate_records(input);
    if (status != NK_OK) {
        return status;
    }

    nk_analysis_audio_metrics audio;
    status = nk_analysis_calculate_audio_metrics(input->measurement, input->stages, &audio);
    if (status != NK_OK) {
        return status;
    }

    nk_feedback_observation result = {0};
    result.night =
        (nk_feedback_night){.days_ago = input->days_ago,
                            .quality = input->stages->quality.quality,
                            .reasons = input->stages->quality.reasons,
                            .tst_min = metrics.tst_min,
                            .sol_min = metrics.sol_min,
                            .snore_min = audio.snore_min,
                            .score = input->score,
                            .weekend = {1, weekend(input->measurement->end_ms, input->tz_min)}};
    if (result.night.quality == NK_ANALYSIS_QUALITY_FAILED ||
        (result.night.reasons & NK_ANALYSIS_Q07)) {
        result.night.score.has_value = 0;
    }

    result.detail.days_ago = input->days_ago;
    result.detail.bed_clock_min =
        (nk_optional_double){1, local_clock(input->measurement->start_ms, input->tz_min)};
    observe_alarm(input, &result);

    if (metrics.has_sleep_interval) {
        result.night.onset_clock_min =
            (nk_optional_double){1, local_clock(metrics.onset_ms, input->tz_min)};
        result.detail.wake_clock_min =
            (nk_optional_double){1, local_clock(metrics.final_wake_ms, input->tz_min)};
        if (input->has_alarm_ms) {
            result.night.wake_early_min =
                (nk_optional_double){1, (input->alarm_ms - metrics.final_wake_ms) / 60000.0};
        }
        if (input->noise_events_complete && input->measurement->mic_used) {
            result.night.noise_awakenings = (nk_optional_int){1, noise_awakenings(input)};
        }
        observe_sound(input, metrics.onset_ms, &result);
        observe_light(input, metrics.final_wake_ms, &result);
    }

    *out_observation = result;
    return NK_OK;
}
