#include "data_reanalysis.h"

#include "data_internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NK_DATA_REANALYSIS_DAY_MS INT64_C(86400000)

static nk_result report(nk_data *data, nk_result result, const char *message) {
    /* 診断文だけは切り詰めを許容する。一覧の内容は切り詰めない。 */
    (void)snprintf(data->last_error, sizeof(data->last_error), "%s", message);
    return result;
}

static nk_result database_error(nk_data *data) {
    return report(data, NK_ERROR_DATABASE, sqlite3_errmsg(data->database));
}

static int integer(sqlite3_stmt *statement, int column, int64_t min, int64_t max, int64_t *out) {
    if (sqlite3_column_type(statement, column) != SQLITE_INTEGER) {
        return 0;
    }
    int64_t value = sqlite3_column_int64(statement, column);
    if (value < min || value > max) {
        return 0;
    }
    *out = value;
    return 1;
}

static int version_text(sqlite3_stmt *statement, int column, char out[NK_NIGHT_ALGO_CAPACITY]) {
    if (sqlite3_column_type(statement, column) != SQLITE_TEXT) {
        return 0;
    }
    const unsigned char *value = sqlite3_column_text(statement, column);
    int size = sqlite3_column_bytes(statement, column);
    if (value == NULL || size <= 0 || size >= NK_NIGHT_ALGO_CAPACITY ||
        memchr(value, '\0', (size_t)size) != NULL) {
        return 0;
    }
    memcpy(out, value, (size_t)size);
    out[size] = '\0';
    return 1;
}

static nk_result read_item(nk_data *data, sqlite3_stmt *statement, const char *algo_ver,
                           nk_data_reanalysis_item *item) {
    int64_t start;
    if (!integer(statement, 0, 1, INT64_MAX, &item->session_id) ||
        !integer(statement, 1, 0, INT64_MAX, &start) ||
        !integer(statement, 2, start, INT64_MAX, &item->end_ms)) {
        return report(data, NK_ERROR_FORMAT, "Invalid reanalysis session metadata");
    }
    item->cause = NK_DATA_REANALYSIS_MISSING;
    if (sqlite3_column_type(statement, 3) == SQLITE_NULL) {
        return NK_OK;
    }
    int64_t id, reasons;
    char previous_version[NK_NIGHT_ALGO_CAPACITY];
    if (!integer(statement, 3, item->session_id, item->session_id, &id) ||
        !version_text(statement, 4, previous_version) ||
        !integer(statement, 5, item->end_ms, INT64_MAX, &item->previous_computed_ms) ||
        !integer(statement, 6, 0, UINT_MAX, &reasons)) {
        return report(data, NK_ERROR_FORMAT, "Invalid previous analysis metadata");
    }
    item->has_previous = 1;
    item->previous_reasons = (unsigned int)reasons;
    item->cause = strcmp(previous_version, algo_ver) == 0 ? NK_DATA_REANALYSIS_HISTORY
                                                          : NK_DATA_REANALYSIS_VERSION;
    return NK_OK;
}

static nk_result append_item(nk_data *data, nk_data_reanalysis_plan *plan, size_t *capacity,
                             const nk_data_reanalysis_item *item) {
    if (plan->count == *capacity) {
        size_t maximum = SIZE_MAX / sizeof(*plan->items);
        size_t next = *capacity == 0 ? 16 : *capacity > maximum / 2 ? maximum : *capacity * 2;
        if (next > maximum) {
            next = maximum;
        }
        if (next <= *capacity) {
            return report(data, NK_ERROR_MEMORY, "Reanalysis plan is too large");
        }
        nk_data_reanalysis_item *items = realloc(plan->items, next * sizeof(*items));
        if (items == NULL) {
            return report(data, NK_ERROR_MEMORY, "Cannot allocate reanalysis entries");
        }
        plan->items = items;
        *capacity = next;
    }
    plan->items[plan->count++] = *item;
    return NK_OK;
}

nk_result nk_data_reanalysis_plan_load(nk_data *data, int64_t now_ms, const char *algo_ver,
                                       nk_data_reanalysis_plan **out_plan) {
    if (data == NULL || data->database == NULL || now_ms < 0 || algo_ver == NULL ||
        algo_ver[0] == '\0' || strlen(algo_ver) >= NK_NIGHT_ALGO_CAPACITY || out_plan == NULL ||
        *out_plan != NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_data_reanalysis_plan *plan = calloc(1, sizeof(*plan));
    if (plan == NULL) {
        return report(data, NK_ERROR_MEMORY, "Cannot allocate reanalysis plan");
    }
    int64_t window = (int64_t)NK_DATA_REANALYSIS_DAYS * NK_DATA_REANALYSIS_DAY_MS;
    plan->from_ms = now_ms >= window ? now_ms - window : 0;
    plan->now_ms = now_ms;
    memcpy(plan->algo_ver, algo_ver, strlen(algo_ver) + 1);
    static const char *sql =
        "SELECT s.id,s.start_ms,s.end_ms,n.session_id,n.algo_ver,n.computed_ms,n.reasons "
        "FROM session s LEFT JOIN night_result n ON n.session_id=s.id "
        "WHERE s.end_ms>=?1 AND s.end_ms<=?2 ORDER BY s.end_ms,s.id;";
    sqlite3_stmt *statement = NULL;
    nk_result result = NK_OK;
    size_t capacity = 0;
    int refresh_history = 0;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 1, plan->from_ms) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 2, now_ms) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step;
        while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
            nk_data_reanalysis_item item = {0};
            result = read_item(data, statement, algo_ver, &item);
            if (result != NK_OK) {
                break;
            }
            if (item.cause != NK_DATA_REANALYSIS_HISTORY) {
                refresh_history = 1;
            }
            if (refresh_history) {
                result = append_item(data, plan, &capacity, &item);
                if (result != NK_OK) {
                    break;
                }
            }
        }
        if (step != SQLITE_DONE && result == NK_OK) {
            result = database_error(data);
        }
    }
    if (sqlite3_errcode(data->database) == SQLITE_NOMEM) {
        result = database_error(data);
    }
    if (sqlite3_finalize(statement) != SQLITE_OK && result == NK_OK) {
        result = database_error(data);
    }
    if (result != NK_OK) {
        nk_data_reanalysis_plan_free(plan);
        return result;
    }
    data->last_error[0] = '\0';
    *out_plan = plan;
    return NK_OK;
}

void nk_data_reanalysis_plan_free(nk_data_reanalysis_plan *plan) {
    if (plan != NULL) {
        free(plan->items);
        free(plan);
    }
}
