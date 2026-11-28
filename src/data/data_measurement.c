#include "data_measurement.h"

#include "data_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NK_DATA_EPOCH_MS INT64_C(30000)

static nk_result report(nk_data *data, nk_result result, const char *message) {
    /* 診断文だけは切り詰めを許容する。計測データは切り詰めない。 */
    (void)snprintf(data->last_error, sizeof(data->last_error), "%s", message);
    return result;
}

static nk_result database_error(nk_data *data) {
    return report(data, NK_ERROR_DATABASE, sqlite3_errmsg(data->database));
}

static nk_result finish(nk_data *data, sqlite3_stmt *statement, nk_result result) {
    if (sqlite3_errcode(data->database) == SQLITE_NOMEM) {
        result = database_error(data);
    }
    if (sqlite3_finalize(statement) != SQLITE_OK && result == NK_OK) {
        result = database_error(data);
    }
    if (sqlite3_errcode(data->database) == SQLITE_NOMEM) {
        result = database_error(data);
    }
    return result;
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

static int number(sqlite3_stmt *statement, int column, double min, double max, double *out) {
    int type = sqlite3_column_type(statement, column);
    if (type != SQLITE_INTEGER && type != SQLITE_FLOAT) {
        return 0;
    }
    double value = sqlite3_column_double(statement, column);
    if (!isfinite(value) || value < min || value > max) {
        return 0;
    }
    *out = value;
    return 1;
}

static int optional_int(sqlite3_stmt *statement, int column, int min, int max,
                        nk_optional_int *out) {
    if (sqlite3_column_type(statement, column) == SQLITE_NULL) {
        *out = (nk_optional_int){0};
        return 1;
    }
    int64_t value;
    if (!integer(statement, column, min, max, &value)) {
        return 0;
    }
    *out = (nk_optional_int){1, (int)value};
    return 1;
}

static int optional_double(sqlite3_stmt *statement, int column, double min, double max,
                           nk_optional_double *out) {
    if (sqlite3_column_type(statement, column) == SQLITE_NULL) {
        *out = (nk_optional_double){0};
        return 1;
    }
    double value;
    if (!number(statement, column, min, max, &value)) {
        return 0;
    }
    *out = (nk_optional_double){1, value};
    return 1;
}

static int text(sqlite3_stmt *statement, int column, char *out, size_t capacity, int nullable) {
    if (nullable && sqlite3_column_type(statement, column) == SQLITE_NULL) {
        out[0] = '\0';
        return 1;
    }
    if (sqlite3_column_type(statement, column) != SQLITE_TEXT) {
        return 0;
    }
    const unsigned char *value = sqlite3_column_text(statement, column);
    int length = sqlite3_column_bytes(statement, column);
    if (value == NULL || length < 0 || (size_t)length >= capacity ||
        memchr(value, '\0', (size_t)length) != NULL) {
        return 0;
    }
    memcpy(out, value, (size_t)length);
    out[length] = '\0';
    return 1;
}

static int date_valid(const char *value) {
    if (value[0] == '\0') {
        return 1;
    }
    if (strlen(value) != 10 || value[4] != '-' || value[7] != '-') {
        return 0;
    }
    int parts[3] = {0};
    int part = 0;
    for (int i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            ++part;
        } else if (value[i] < '0' || value[i] > '9') {
            return 0;
        } else {
            parts[part] = parts[part] * 10 + value[i] - '0';
        }
    }
    int year = parts[0], month = parts[1], day = parts[2];
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1 || month < 1 || month > 12 || day < 1) {
        return 0;
    }
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[month - 1] + (month == 2 && leap);
}

static nk_result prepare(nk_data *data, const char *sql, int64_t session_id, sqlite3_stmt **out) {
    if (sqlite3_prepare_v2(data->database, sql, -1, out, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    if (sqlite3_bind_int64(*out, 1, session_id) != SQLITE_OK) {
        return finish(data, *out, database_error(data));
    }
    return NK_OK;
}

static nk_result read_session(nk_data *data, nk_data_measurement *measurement) {
    static const char *sql =
        "SELECT start_ms,end_ms,tz_min,target_sleep_min,alarm_ms,mic_used,light_used,"
        "placement,night_date,app_ver,algo_ver,end_reason FROM session WHERE id=?1;";
    static const char *reasons[] = {"USER_STOP",      "ALARM_STOP",  "TIMEOUT_14H",
                                    "SERVICE_KILLED", "BATTERY_LOW", "ERROR"};
    sqlite3_stmt *statement = NULL;
    nk_result result = prepare(data, sql, measurement->session_id, &statement);
    if (result != NK_OK) {
        return result;
    }
    int step = sqlite3_step(statement);
    if (step == SQLITE_DONE) {
        result = report(data, NK_ERROR_ARGUMENT, "Session not found");
    } else if (step != SQLITE_ROW) {
        result = database_error(data);
    } else if (sqlite3_column_type(statement, 1) == SQLITE_NULL) {
        result =
            report(data, NK_ERROR_ALREADY_RUNNING, "Stop recording before loading analysis input");
    } else {
        int64_t tz, target, mic, light;
        char reason[32];
        if (!integer(statement, 0, 0, INT64_MAX, &measurement->start_ms) ||
            !integer(statement, 1, measurement->start_ms, INT64_MAX, &measurement->end_ms) ||
            measurement->end_ms - measurement->start_ms >
                NK_DATA_EPOCH_MS * NK_DATA_MEASUREMENT_MAX_EPOCHS ||
            !integer(statement, 2, -840, 840, &tz) ||
            !integer(statement, 3, INT_MIN, INT_MAX, &target) ||
            !integer(statement, 5, 0, 1, &mic) || !integer(statement, 6, 0, 1, &light) ||
            !text(statement, 7, measurement->placement, sizeof(measurement->placement), 1) ||
            !text(statement, 8, measurement->night_date, sizeof(measurement->night_date), 1) ||
            !text(statement, 9, measurement->app_ver, sizeof(measurement->app_ver), 0) ||
            !text(statement, 10, measurement->algo_ver, sizeof(measurement->algo_ver), 0) ||
            !text(statement, 11, reason, sizeof(reason), 0) ||
            !date_valid(measurement->night_date)) {
            result = report(data, NK_ERROR_FORMAT, "Invalid stored session");
        } else {
            measurement->tz_min = (int)tz;
            measurement->target_sleep_min = (int)target;
            measurement->mic_used = (int)mic;
            measurement->light_used = (int)light;
            size_t i = 0;
            while (i < sizeof(reasons) / sizeof(reasons[0]) && strcmp(reason, reasons[i]) != 0) {
                ++i;
            }
            if (i == sizeof(reasons) / sizeof(reasons[0])) {
                result = report(data, NK_ERROR_FORMAT, "Unknown session end reason");
            } else {
                measurement->end_reason = (nk_session_end_reason)i;
            }
            if (sqlite3_column_type(statement, 4) != SQLITE_NULL) {
                if (!integer(statement, 4, 0, INT64_MAX, &measurement->alarm_ms)) {
                    result = report(data, NK_ERROR_FORMAT, "Invalid alarm timestamp");
                } else {
                    measurement->has_alarm_ms = 1;
                }
            }
        }
    }
    return finish(data, statement, result);
}

static int read_epoch(sqlite3_stmt *statement, nk_epoch_record *epoch) {
    int64_t flags;
    if (!number(statement, 1, 0.0, 1.0, &epoch->acc_cov) ||
        !number(statement, 2, 0.0, 1.0, &epoch->mic_cov) ||
        !optional_int(statement, 3, 0, 30, &epoch->move_n) ||
        !optional_double(statement, 4, 0.0, HUGE_VAL, &epoch->move_mg) ||
        !optional_double(statement, 5, 0.0, HUGE_VAL, &epoch->micro_mg) ||
        !optional_int(statement, 6, 0, 1, &epoch->posture) ||
        !optional_double(statement, 7, -HUGE_VAL, HUGE_VAL, &epoch->snd_db_mean) ||
        !optional_double(statement, 8, -HUGE_VAL, HUGE_VAL, &epoch->snd_db_p95) ||
        !optional_int(statement, 9, 0, 30, &epoch->snore_s) ||
        !optional_double(statement, 10, 0.0, HUGE_VAL, &epoch->breath_bpm) ||
        !optional_double(statement, 11, 0.0, 1.0, &epoch->breath_q) ||
        !optional_double(statement, 12, 0.0, HUGE_VAL, &epoch->lux) ||
        !integer(statement, 13, 0, UINT_MAX, &flags)) {
        return 0;
    }
    epoch->flags = (unsigned int)flags;
    return 1;
}

static nk_result read_epochs(nk_data *data, nk_data_measurement *measurement) {
    int64_t duration = measurement->end_ms - measurement->start_ms;
    measurement->epoch_count =
        (size_t)(duration / NK_DATA_EPOCH_MS + (duration % NK_DATA_EPOCH_MS != 0));
    if (measurement->epoch_count) {
        measurement->epochs = calloc(measurement->epoch_count, sizeof(*measurement->epochs));
        if (measurement->epochs == NULL) {
            return report(data, NK_ERROR_MEMORY, "Could not allocate epochs");
        }
    }
    for (size_t i = 0; i < measurement->epoch_count; ++i) {
        measurement->epochs[i] = (nk_epoch_record){
            .session_id = measurement->session_id,
            .idx = (int)i,
            .flags = NK_EPF_GAP_ACC | (measurement->mic_used ? NK_EPF_GAP_MIC : 0)};
    }
    static const char *sql =
        "SELECT idx,acc_cov,mic_cov,move_n,move_mg,micro_mg,posture,snd_db_mean,snd_db_p95,"
        "snore_s,breath_bpm,breath_q,lux,flags FROM epoch WHERE session_id=?1 ORDER BY idx;";
    sqlite3_stmt *statement = NULL;
    nk_result result = prepare(data, sql, measurement->session_id, &statement);
    if (result != NK_OK) {
        return result;
    }
    int step;
    int64_t previous = -1;
    while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
        int64_t idx;
        if (!integer(statement, 0, 0, NK_DATA_MEASUREMENT_MAX_EPOCHS - 1, &idx) ||
            idx <= previous || (size_t)idx >= measurement->epoch_count ||
            !read_epoch(statement, &measurement->epochs[idx])) {
            result = report(data, NK_ERROR_FORMAT, "Invalid stored epoch");
            break;
        }
        previous = idx;
    }
    if (step != SQLITE_DONE && result == NK_OK) {
        result = database_error(data);
    }
    return finish(data, statement, result);
}

static nk_result read_event(nk_data *data, sqlite3_stmt *statement,
                            const nk_data_measurement *measurement, nk_event_record *event) {
    static const char *types[] = {"TURN",        "SNORE",      "NOISE",   "GAP_START", "GAP_END",
                                  "SOUND_START", "SOUND_STOP", "CURTAIN", "ALARM",     "USER"};
    char type[16];
    if (!integer(statement, 0, measurement->start_ms, measurement->end_ms, &event->t_ms) ||
        !integer(statement, 1, 0, INT64_MAX, &event->dur_ms) ||
        !text(statement, 2, type, sizeof(type), 0) ||
        !optional_double(statement, 3, -HUGE_VAL, HUGE_VAL, &event->value)) {
        return report(data, NK_ERROR_FORMAT, "Invalid stored event");
    }
    size_t i = 0;
    while (i < sizeof(types) / sizeof(types[0]) && strcmp(type, types[i]) != 0) {
        ++i;
    }
    if (i == sizeof(types) / sizeof(types[0])) {
        return report(data, NK_ERROR_FORMAT, "Unknown event type");
    }
    event->session_id = measurement->session_id;
    event->type = (nk_event_type)i;
    if (event->value.has_value &&
        (event->type == NK_EVENT_SOUND_START || event->type == NK_EVENT_SOUND_STOP ||
         event->type == NK_EVENT_ALARM) &&
        (event->value.value < 0.0 || event->value.value > INT_MAX ||
         (double)(int)event->value.value != event->value.value)) {
        return report(data, NK_ERROR_FORMAT, "Invalid event identifier or count");
    }
    if (sqlite3_column_type(statement, 4) != SQLITE_NULL) {
        char reason[NK_DATA_MEASUREMENT_REASON_CAPACITY];
        if (!text(statement, 4, reason, sizeof(reason), 0)) {
            return report(data, NK_ERROR_FORMAT, "Invalid event reason");
        }
        size_t length = strlen(reason) + 1;
        char *owned = malloc(length);
        if (owned == NULL) {
            return report(data, NK_ERROR_MEMORY, "Could not allocate event reason");
        }
        memcpy(owned, reason, length);
        event->reason = owned;
    }
    return NK_OK;
}

static nk_result read_events(nk_data *data, nk_data_measurement *measurement) {
    sqlite3_stmt *statement = NULL;
    nk_result result = prepare(data, "SELECT COUNT(*) FROM event WHERE session_id=?1;",
                               measurement->session_id, &statement);
    if (result != NK_OK) {
        return result;
    }
    int64_t count = 0;
    if (sqlite3_step(statement) != SQLITE_ROW) {
        result = database_error(data);
    } else if (!integer(statement, 0, 0, NK_DATA_MEASUREMENT_MAX_EVENTS, &count)) {
        result = report(data, NK_ERROR_FORMAT, "Too many events");
    }
    result = finish(data, statement, result);
    if (result != NK_OK) {
        return result;
    }
    if (count) {
        measurement->events = calloc((size_t)count, sizeof(*measurement->events));
        if (measurement->events == NULL) {
            return report(data, NK_ERROR_MEMORY, "Could not allocate events");
        }
    }
    result = prepare(data,
                     "SELECT t_ms,dur_ms,type,value,reason FROM event "
                     "WHERE session_id=?1 ORDER BY t_ms,id;",
                     measurement->session_id, &statement);
    if (result != NK_OK) {
        return result;
    }
    int step;
    while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
        if (measurement->event_count >= (size_t)count) {
            result = report(data, NK_ERROR_FORMAT, "Event count changed while reading");
            break;
        }
        result = read_event(data, statement, measurement,
                            &measurement->events[measurement->event_count]);
        if (result != NK_OK) {
            break;
        }
        ++measurement->event_count;
    }
    if (step != SQLITE_DONE && result == NK_OK) {
        result = database_error(data);
    }
    if (result == NK_OK && measurement->event_count != (size_t)count) {
        result = report(data, NK_ERROR_FORMAT, "Event count changed while reading");
    }
    return finish(data, statement, result);
}

void nk_data_measurement_free(nk_data_measurement *measurement) {
    if (measurement != NULL) {
        for (size_t i = 0; i < measurement->event_count; ++i) {
            /* loadが確保したコピー。呼び出し側の借用ポインタは入れない。 */
            free((void *)measurement->events[i].reason);
        }
        free(measurement->events);
        free(measurement->epochs);
        free(measurement);
    }
}

nk_result nk_data_measurement_load(nk_data *data, int64_t session_id,
                                   nk_data_measurement **out_measurement) {
    if (data == NULL || data->database == NULL || session_id <= 0 || out_measurement == NULL ||
        *out_measurement != NULL) {
        return NK_ERROR_ARGUMENT;
    }
    int owns_transaction = sqlite3_get_autocommit(data->database);
    if (owns_transaction && sqlite3_exec(data->database, "BEGIN;", NULL, NULL, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_data_measurement *measurement = calloc(1, sizeof(*measurement));
    nk_result result = NK_OK;
    if (measurement == NULL) {
        result = report(data, NK_ERROR_MEMORY, "Could not allocate measurement");
    } else {
        measurement->session_id = session_id;
        result = read_session(data, measurement);
        if (result == NK_OK) {
            result = read_epochs(data, measurement);
        }
        if (result == NK_OK) {
            result = read_events(data, measurement);
        }
    }
    if (owns_transaction) {
        if (result == NK_OK &&
            sqlite3_exec(data->database, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
            result = database_error(data);
        }
        if (result != NK_OK) {
            /* ROLLBACKが成功した場合は、読み込みで生じた最初の診断を保持する。 */
            if (sqlite3_exec(data->database, "ROLLBACK;", NULL, NULL, NULL) != SQLITE_OK) {
                result = database_error(data);
            }
        }
    }
    if (result != NK_OK) {
        nk_data_measurement_free(measurement);
        return result;
    }
    data->last_error[0] = '\0';
    *out_measurement = measurement;
    return NK_OK;
}
