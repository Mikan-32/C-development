#include "render.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static nk_result copy_text(const char *source, char *destination, size_t capacity) {
    size_t length = strlen(source);
    if (length >= capacity) {
        return NK_ERROR_FORMAT;
    }
    memcpy(destination, source, length + 1);
    return NK_OK;
}

nk_result nk_feedback_format_clock(double minutes, char *out_text, size_t capacity) {
    if (out_text == NULL || capacity == 0 || !isfinite(minutes)) {
        return NK_ERROR_ARGUMENT;
    }
    double clock = fmod(minutes, 1440.0);
    if (clock < 0.0) {
        clock += 1440.0;
    }
    int rounded = (int)floor(clock + 0.5) % 1440;
    char text[32];
    int count = snprintf(text, sizeof(text), "%d:%02d", rounded / 60, rounded % 60);
    if (count < 0 || (size_t)count >= sizeof(text)) {
        return NK_ERROR_FORMAT;
    }
    return copy_text(text, out_text, capacity);
}

nk_result nk_feedback_format_duration(double minutes, char *out_text, size_t capacity) {
    if (out_text == NULL || capacity == 0 || !isfinite(minutes) || minutes < 0.0 ||
        minutes > INT_MAX) {
        return NK_ERROR_ARGUMENT;
    }
    int rounded = (int)floor(minutes + 0.5);
    char text[64];
    int count;
    if (rounded < 60) {
        count = snprintf(text, sizeof(text), "%d分", rounded);
    } else if (rounded % 60 == 0) {
        count = snprintf(text, sizeof(text), "%d時間", rounded / 60);
    } else {
        count = snprintf(text, sizeof(text), "%d時間%d分", rounded / 60, rounded % 60);
    }
    if (count < 0 || (size_t)count >= sizeof(text)) {
        return NK_ERROR_FORMAT;
    }
    return copy_text(text, out_text, capacity);
}

static int valid_name(const char *name) {
    if (name == NULL || *name == '\0') {
        return 0;
    }
    for (const char *p = name; *p != '\0'; ++p) {
        if (!(*p >= 'a' && *p <= 'z') && !(*p >= '0' && *p <= '9') && *p != '_') {
            return 0;
        }
    }
    return 1;
}

static nk_result append_text(char *destination, size_t capacity, size_t *used, const char *source,
                             size_t length) {
    if (length >= capacity - *used) {
        return NK_ERROR_FORMAT;
    }
    memcpy(destination + *used, source, length);
    *used += length;
    destination[*used] = '\0';
    return NK_OK;
}

static nk_result expand(const char *pattern, const nk_feedback_text_value *values,
                        size_t value_count, char *destination, size_t capacity) {
    size_t used = 0;
    const char *cursor = pattern;
    while (*cursor != '\0') {
        const char *open = strchr(cursor, '{');
        size_t length = open == NULL ? strlen(cursor) : (size_t)(open - cursor);
        nk_result status = append_text(destination, capacity, &used, cursor, length);
        if (status != NK_OK || open == NULL) {
            return status;
        }
        const char *close = strchr(open + 1, '}');
        if (close == NULL) {
            return NK_ERROR_FORMAT;
        }
        size_t name_length = (size_t)(close - open - 1);
        const char *replacement = NULL;
        for (size_t i = 0; i < value_count; ++i) {
            if (strlen(values[i].name) == name_length &&
                strncmp(values[i].name, open + 1, name_length) == 0) {
                replacement = values[i].value;
                break;
            }
        }
        if (replacement == NULL) {
            return NK_ERROR_FORMAT;
        }
        status = append_text(destination, capacity, &used, replacement, strlen(replacement));
        if (status != NK_OK) {
            return status;
        }
        cursor = close + 1;
    }
    destination[used] = '\0';
    return NK_OK;
}

nk_result nk_feedback_render(const nk_feedback_choice *choice, const nk_feedback_text_value *values,
                             size_t value_count, nk_feedback_message *out_message) {
    if (choice == NULL || out_message == NULL || value_count > NK_FB_VALUE_LIMIT ||
        (value_count != 0 && values == NULL) ||
        (choice->is_fallback != 0 && choice->is_fallback != 1) ||
        (choice->is_fallback && choice->rule != NK_FB_RULE_09)) {
        return NK_ERROR_ARGUMENT;
    }
    const nk_feedback_template *item = nk_feedback_get_template(choice->rule, choice->variant);
    if (item == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    for (size_t i = 0; i < value_count; ++i) {
        if (!valid_name(values[i].name) || values[i].value == NULL || values[i].value[0] == '\0') {
            return NK_ERROR_ARGUMENT;
        }
        for (size_t j = 0; j < i; ++j) {
            if (strcmp(values[i].name, values[j].name) == 0) {
                return NK_ERROR_ARGUMENT;
            }
        }
    }

    nk_feedback_message result = {
        .rule = choice->rule, .variant = choice->variant, .priority = item->priority};
    nk_result status = copy_text(item->rule_id, result.rule_id, sizeof(result.rule_id));
    if (status == NK_OK) {
        status = expand(item->title, values, value_count, result.title, sizeof(result.title));
    }
    if (status == NK_OK) {
        status = expand(item->body, values, value_count, result.body, sizeof(result.body));
    }
    for (size_t i = 0; i < 3 && status == NK_OK; ++i) {
        if (item->evidence[i].name != NULL) {
            nk_feedback_evidence *evidence = &result.evidence[result.evidence_count];
            status = expand(item->evidence[i].name, values, value_count, evidence->name,
                            sizeof(evidence->name));
            if (status == NK_OK) {
                status = expand(item->evidence[i].value, values, value_count, evidence->value,
                                sizeof(evidence->value));
            }
            ++result.evidence_count;
        }
        if (status == NK_OK && item->steps[i] != NULL && !(choice->is_fallback && i > 0)) {
            status = expand(item->steps[i], values, value_count, result.steps[result.step_count],
                            sizeof(result.steps[0]));
            ++result.step_count;
        }
    }
    if (status != NK_OK) {
        return status;
    }
    *out_message = result;
    return NK_OK;
}
