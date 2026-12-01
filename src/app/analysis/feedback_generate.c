#include "feedback_generate.h"

#include "data_feedback.h"
#include "feedback_history.h"
#include "night_analysis.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct json_buffer {
    char *text;
    size_t capacity;
    size_t used;
    int failed;
} json_buffer;

static void append(json_buffer *buffer, const char *text) {
    size_t size = strlen(text);
    if (buffer->failed || size >= buffer->capacity - buffer->used) {
        buffer->failed = 1;
        return;
    }
    memcpy(buffer->text + buffer->used, text, size + 1);
    buffer->used += size;
}

static void quote(json_buffer *buffer, const char *text) {
    append(buffer, "\"");
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        char escaped[7];
        if (*p == '"' || *p == '\\') {
            escaped[0] = '\\';
            escaped[1] = (char)*p;
            escaped[2] = '\0';
        } else if (*p < 0x20) {
            /* 制御文字は必ず6文字とNULに収まる。 */
            (void)snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned int)*p);
        } else {
            escaped[0] = (char)*p;
            escaped[1] = '\0';
        }
        append(buffer, escaped);
    }
    append(buffer, "\"");
}

static nk_result encode(const nk_feedback_advice *advice, int home, int list_index,
                        nk_data_feedback *record) {
    const nk_feedback_message *message = &advice->message;
    json_buffer json = {record->message_json, sizeof(record->message_json), 0, 0};
    append(&json, "{\"title\":");
    quote(&json, message->title);
    append(&json, ",\"body\":");
    quote(&json, message->body);
    append(&json, ",\"evidence\":[");
    for (size_t i = 0; i < message->evidence_count; ++i) {
        append(&json, i ? ",{\"name\":" : "{\"name\":");
        quote(&json, message->evidence[i].name);
        append(&json, ",\"value\":");
        quote(&json, message->evidence[i].value);
        append(&json, "}");
    }
    append(&json, "],\"steps\":[");
    for (size_t i = 0; i < message->step_count; ++i) {
        if (i) {
            append(&json, ",");
        }
        quote(&json, message->steps[i]);
    }
    append(&json, "]}");
    if (json.failed) {
        return NK_ERROR_FORMAT;
    }
    int count = snprintf(record->values_json, sizeof(record->values_json),
                         "{\"home\":%s,\"list_index\":%d}", home ? "true" : "false", list_index);
    if (count < 0 || (size_t)count >= sizeof(record->values_json)) {
        return NK_ERROR_FORMAT;
    }
    if (advice->action.type != NK_FB_ACTION_NONE) {
        count = snprintf(record->action_json, sizeof(record->action_json),
                         "{\"type\":%d,\"value\":%d,\"requires_confirmation\":%s}",
                         (int)advice->action.type, advice->action.value,
                         advice->action.requires_confirmation ? "true" : "false");
        if (count < 0 || (size_t)count >= sizeof(record->action_json)) {
            return NK_ERROR_FORMAT;
        }
    }
    return NK_OK;
}

void nk_app_generated_feedback_free(nk_app_generated_feedback *feedback) {
    free(feedback);
}

nk_result nk_app_generate_feedback(nk_data *data, int64_t session_id,
                                   const nk_app_feedback_request *request,
                                   nk_app_generated_feedback **out_feedback) {
    if (data == NULL || session_id <= 0 || request == NULL || out_feedback == NULL ||
        *out_feedback != NULL || request->generated_ms < 0 || request->target_sleep_min < 360 ||
        request->target_sleep_min > 540 ||
        (request->alarm_clock_min.has_value && !isfinite(request->alarm_clock_min.value)) ||
        (request->automode_on.has_value && request->automode_on.value != 0 &&
         request->automode_on.value != 1)) {
        return NK_ERROR_ARGUMENT;
    }
    nk_data_night_history *history = NULL;
    nk_app_feedback_inputs *inputs = NULL;
    nk_app_generated_feedback *output = calloc(1, sizeof(*output));
    nk_feedback_advice *previews = calloc(NK_FB_RULE_COUNT + 2, sizeof(*previews));
    nk_data_feedback *records = calloc(NK_FB_LIST_CAPACITY + 1, sizeof(*records));
    nk_result result = NK_OK;
    size_t count = 0;
    if (output == NULL || previews == NULL || records == NULL) {
        result = NK_ERROR_MEMORY;
        goto cleanup;
    }
    result = nk_data_night_history_load(data, session_id, NK_APP_ALGO_VER, &history);
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_app_build_feedback_inputs(history, request->observations, &inputs);
    if (result != NK_OK) {
        goto cleanup;
    }

    nk_app_feedback_history operation_history;
    result = nk_app_load_feedback_history(data, request->generated_ms, request->tz_min,
                                          history->anchor_date, inputs->recorded_nights,
                                          request->evidence_changed, &operation_history);
    if (result != NK_OK) {
        goto cleanup;
    }
    nk_feedback_night nights[NK_FB_NIGHT_CAPACITY];
    memcpy(nights, inputs->nights, sizeof(nights));
    for (size_t i = 0; i < inputs->night_count; ++i) {
        if (nights[i].days_ago > INT_MAX - operation_history.day_offset) {
            result = NK_ERROR_FORMAT;
            goto cleanup;
        }
        nights[i].days_ago += operation_history.day_offset;
    }

    nk_feedback_rule_input rules_input = {.nights = nights,
                                          .night_count = inputs->night_count,
                                          .target_sleep_min = request->target_sleep_min,
                                          .curtain_connected = request->curtain_connected,
                                          .curtain_before_alarm = request->curtain_before_alarm};
    nk_feedback_rule_result rules;
    result = nk_feedback_evaluate_rules(&rules_input, &rules);
    if (result != NK_OK) {
        goto cleanup;
    }
    nk_feedback_advice_context context = {.alarm_clock_min = request->alarm_clock_min,
                                          .automode_on = request->automode_on};
    memcpy(context.nights, inputs->details, sizeof(context.nights));
    for (size_t i = 0; i < inputs->night_count; ++i) {
        context.nights[i].days_ago = nights[i].days_ago;
    }
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        if (!rules.matched[rule]) {
            continue;
        }
        nk_feedback_choice choice = {.rule = (nk_feedback_rule)rule,
                                     .variant =
                                         rule == 11 ? rules.fb11_variant : NK_FB_VARIANT_DEFAULT};
        result = nk_feedback_build_advice(&rules_input, &choice, &context, &previews[rule]);
        if (result == NK_ERROR_FORMAT) {
            rules.matched[rule] = 0;
            result = NK_OK;
        } else if (result != NK_OK) {
            goto cleanup;
        }
    }
    nk_feedback_selection_context selection = operation_history.selection;
    result = nk_feedback_select(&rules, &selection, &output->selection);
    if (result != NK_OK) {
        goto cleanup;
    }
    nk_feedback_choice fallback = {.rule = NK_FB_RULE_09, .is_fallback = 1};
    result = nk_feedback_render(&fallback, NULL, 0, &previews[NK_FB_RULE_COUNT + 1].message);
    if (result != NK_OK) {
        goto cleanup;
    }
    /* 一覧とホームの和集合を保存する。同じ規則は1行にまとめる。 */
    for (size_t i = 0; i <= output->selection.list_count; ++i) {
        int is_home = i == output->selection.list_count;
        nk_feedback_choice choice = is_home ? output->selection.home : output->selection.list[i];
        if (choice.rule == NK_FB_RULE_NONE) {
            continue;
        }
        const nk_feedback_advice *advice =
            &previews[choice.is_fallback ? NK_FB_RULE_COUNT + 1 : choice.rule];
        if (is_home) {
            output->home = *advice;
        } else {
            output->list[i] = *advice;
        }
        size_t existing = 0;
        while (existing < count && records[existing].rule != (int)choice.rule) {
            ++existing;
        }
        if (existing < count) {
            result = encode(advice, 1, (int)existing, &records[existing]);
        } else {
            nk_data_feedback *record = &records[count++];
            record->session_id = session_id;
            record->generated_ms = request->generated_ms;
            record->rule = (int)choice.rule;
            record->variant = (int)choice.variant;
            record->is_fallback = choice.is_fallback;
            strcpy(record->night_date, history->anchor_date);
            strcpy(record->algo_ver, NK_APP_ALGO_VER);
            result = encode(advice, is_home, is_home ? -1 : (int)i, record);
        }
        if (result != NK_OK) {
            goto cleanup;
        }
    }
    result = nk_data_feedback_replace(data, session_id, request->generated_ms, records, count);
cleanup:
    nk_data_night_history_free(history);
    nk_app_feedback_inputs_free(inputs);
    free(previews);
    free(records);
    if (result != NK_OK) {
        nk_app_generated_feedback_free(output);
        return result;
    }
    *out_feedback = output;
    return NK_OK;
}
