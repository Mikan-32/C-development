#include "feedback_history.h"

#include "data_feedback.h"

#include <limits.h>
#include <string.h>

#define NK_APP_HISTORY_DAY_MS INT64_C(86400000)

_Static_assert(NK_DATA_FEEDBACK_RULES == NK_FB_RULE_COUNT, "Rule counts differ");

static int64_t local_day(int64_t timestamp, int tz_min) {
    int64_t day = timestamp / NK_APP_HISTORY_DAY_MS;
    int64_t remainder = timestamp % NK_APP_HISTORY_DAY_MS + (int64_t)tz_min * 60000;
    return day + (remainder >= NK_APP_HISTORY_DAY_MS) - (remainder < 0);
}

static int date_day(const char *text, int64_t *out) {
    if (text == NULL || strlen(text) != 10 || text[4] != '-' || text[7] != '-') {
        return 0;
    }
    int parts[3] = {0};
    int part = 0;
    for (int i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            ++part;
        } else if (text[i] < '0' || text[i] > '9') {
            return 0;
        } else {
            parts[part] = parts[part] * 10 + text[i] - '0';
        }
    }
    int year = parts[0], month = parts[1], day = parts[2];
    static const int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1 || month < 1 || month > 12 || day < 1) {
        return 0;
    }
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (day > lengths[month - 1] + (month == 2 && leap)) {
        return 0;
    }
    int previous = year - 1;
    int64_t value =
        (int64_t)previous * 365 + previous / 4 - previous / 100 + previous / 400 + day - 719163;
    for (int i = 1; i < month; ++i) {
        value += lengths[i - 1] + (i == 2 && leap);
    }
    *out = value;
    return 1;
}

static nk_optional_int age(nk_data_feedback_time time, int64_t today, int tz_min) {
    if (!time.has_value) {
        return (nk_optional_int){0};
    }
    int64_t days = today - local_day(time.value, tz_min);
    return (nk_optional_int){1, days < 0 ? 0 : days > INT_MAX ? INT_MAX : (int)days};
}

nk_result nk_app_load_feedback_history(nk_data *data, int64_t now_ms, int tz_min,
                                       const char *anchor_date, int recorded_nights,
                                       const int *evidence_changed,
                                       nk_app_feedback_history *out_history) {
    int64_t anchor;
    if (data == NULL || now_ms < 0 || tz_min < -840 || tz_min > 840 || recorded_nights < 0 ||
        out_history == NULL || !date_day(anchor_date, &anchor)) {
        return NK_ERROR_ARGUMENT;
    }
    if (evidence_changed != NULL) {
        for (int i = 0; i <= NK_FB_RULE_COUNT; ++i) {
            if ((evidence_changed[i] != 0 && evidence_changed[i] != 1) ||
                (i == 0 && evidence_changed[i] != 0)) {
                return NK_ERROR_ARGUMENT;
            }
        }
    }
    nk_data_feedback_state stored[NK_DATA_FEEDBACK_RULES];
    nk_result result = nk_data_feedback_history(data, stored);
    if (result != NK_OK) {
        return result;
    }
    int64_t today = local_day(now_ms, tz_min);
    int64_t offset = today - anchor;
    nk_app_feedback_history history = {.selection = {.recorded_nights = recorded_nights},
                                       .day_offset = offset < 0         ? 0
                                                     : offset > INT_MAX ? INT_MAX
                                                                        : (int)offset};
    for (int rule = 1; rule <= NK_FB_RULE_COUNT; ++rule) {
        nk_data_feedback_state state = stored[rule - 1];
        history.selection.history[rule] =
            (nk_feedback_rule_history){.shown_days_ago = age(state.shown, today, tz_min),
                                       .closed_days_ago = age(state.closed, today, tz_min),
                                       .applied_days_ago = age(state.applied, today, tz_min)};
        history.selection.evidence_changed[rule] = evidence_changed ? evidence_changed[rule] : 0;
    }
    *out_history = history;
    return NK_OK;
}
