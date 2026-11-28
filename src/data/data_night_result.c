#include "data_night_result.h"

#include "data_internal.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define NK_NIGHT_COLUMNS                                                                           \
    "session_id,algo_ver,computed_ms,quality,reasons,confidence,stage_confidence,"                 \
    "valid_min,tib_min,unknown_min,tst_min,sol_min,waso_min,se,deep_min,light_min,"                \
    "wake_min,snore_min,breath_bpm,awakenings,turns,score,score_reference_only,"                   \
    "onset_ms,final_wake_ms,score_parts,hypnogram,mood"

#define NK_NIGHT_Q07 (1U << 7)

static nk_result report(nk_data *data, nk_result code, const char *message) {
    /* 診断文は切り詰めを許容する。snprintfが末尾のNULを保証する。 */
    (void)snprintf(data->last_error, sizeof(data->last_error), "%s", message);
    return code;
}

static nk_result database_error(nk_data *data) {
    return report(data, NK_ERROR_DATABASE, sqlite3_errmsg(data->database));
}

static nk_result finish(nk_data *data, sqlite3_stmt *statement, nk_result result) {
    int code = sqlite3_finalize(statement);
    if (code != SQLITE_OK && result == NK_OK) {
        result = database_error(data);
    }
    if (result == NK_OK) {
        data->last_error[0] = '\0';
    }
    return result;
}

static int text_valid(const char *text, size_t capacity) {
    return memchr(text, '\0', capacity) != NULL;
}

static int valid(const nk_data_night_result *record) {
    if (record->session_id <= 0 || record->computed_ms < 0 ||
        !text_valid(record->algo_ver, sizeof(record->algo_ver)) || record->algo_ver[0] == '\0' ||
        !text_valid(record->quality, sizeof(record->quality)) ||
        !text_valid(record->confidence, sizeof(record->confidence)) ||
        !text_valid(record->stage_confidence, sizeof(record->stage_confidence)) ||
        !text_valid(record->score_parts, sizeof(record->score_parts)) ||
        (strcmp(record->quality, "OK") && strcmp(record->quality, "INSUFFICIENT") &&
         strcmp(record->quality, "FAILED")) ||
        (record->confidence[0] && strcmp(record->confidence, "HIGH") &&
         strcmp(record->confidence, "MED") && strcmp(record->confidence, "LOW")) ||
        (record->stage_confidence[0] && strcmp(record->stage_confidence, "MED") &&
         strcmp(record->stage_confidence, "LOW")) ||
        !isfinite(record->valid_min) || record->valid_min < 0.0 || !isfinite(record->tib_min) ||
        record->tib_min < 0.0 || !isfinite(record->unknown_min) || record->unknown_min < 0.0 ||
        record->stage_count > NK_NIGHT_STAGE_CAPACITY ||
        (record->has_sleep_interval != 0 && record->has_sleep_interval != 1) ||
        (record->score_reference_only != 0 && record->score_reference_only != 1) ||
        (record->has_sleep_interval &&
         (record->onset_ms < 0 || record->final_wake_ms < record->onset_ms))) {
        return 0;
    }

    int failed = strcmp(record->quality, "FAILED") == 0;
    for (size_t i = 0; i < NK_NIGHT_METRIC_COUNT; ++i) {
        nk_optional_double value = record->metrics[i];
        if (value.has_value && (failed || !isfinite(value.value) || value.value < 0.0 ||
                                (i == NK_NIGHT_SE && value.value > 1.0) ||
                                (i == NK_NIGHT_BREATH && value.value <= 0.0))) {
            return 0;
        }
    }
    if ((record->awakenings.has_value && (failed || record->awakenings.value < 0)) ||
        (record->turns.has_value && (failed || record->turns.value < 0)) ||
        (record->mood.has_value && (record->mood.value < 1 || record->mood.value > 3)) ||
        (failed && (record->stage_count || record->has_sleep_interval || record->confidence[0] ||
                    record->stage_confidence[0]))) {
        return 0;
    }
    if (strcmp(record->quality, "INSUFFICIENT") == 0 &&
        (strcmp(record->confidence, "HIGH") == 0 || strcmp(record->confidence, "MED") == 0 ||
         strcmp(record->stage_confidence, "MED") == 0)) {
        return 0;
    }
    if (record->score.has_value) {
        if (failed || (record->reasons & NK_NIGHT_Q07) || record->score.value < 0 ||
            record->score.value > 100 || record->score_parts[0] == '\0' ||
            record->score_reference_only != (strcmp(record->quality, "INSUFFICIENT") == 0)) {
            return 0;
        }
    } else if (record->score_parts[0] || record->score_reference_only) {
        return 0;
    }
    for (size_t i = 0; i < record->stage_count; ++i) {
        if (record->hypnogram[i] > 3) {
            return 0;
        }
    }
    return 1;
}

static nk_result check_session(nk_data *data, const nk_data_night_result *record) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, "SELECT start_ms,end_ms FROM session WHERE id=?1;", -1,
                           &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_result result = NK_OK;
    if (sqlite3_bind_int64(statement, 1, record->session_id) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step = sqlite3_step(statement);
        if (step == SQLITE_DONE) {
            result = report(data, NK_ERROR_ARGUMENT, "Session not found");
        } else if (step != SQLITE_ROW) {
            result = database_error(data);
        } else if (sqlite3_column_type(statement, 1) == SQLITE_NULL) {
            result =
                report(data, NK_ERROR_ALREADY_RUNNING, "Stop recording before saving analysis");
        } else {
            int64_t start = sqlite3_column_int64(statement, 0);
            int64_t end = sqlite3_column_int64(statement, 1);
            if (sqlite3_column_type(statement, 0) != SQLITE_INTEGER ||
                sqlite3_column_type(statement, 1) != SQLITE_INTEGER || start < 0 || end < start) {
                result = report(data, NK_ERROR_FORMAT, "Invalid stored session timestamps");
            } else if (record->computed_ms < end ||
                       (record->has_sleep_interval &&
                        (record->onset_ms < start || record->final_wake_ms > end))) {
                result = report(data, NK_ERROR_ARGUMENT, "Analysis timestamps are outside session");
            }
        }
    }
    return finish(data, statement, result);
}

static int bind_text(sqlite3_stmt *statement, int index, const char *text) {
    return text[0] ? sqlite3_bind_text(statement, index, text, -1, SQLITE_TRANSIENT)
                   : sqlite3_bind_null(statement, index);
}

static int bind_int(sqlite3_stmt *statement, int index, nk_optional_int value) {
    return value.has_value ? sqlite3_bind_int(statement, index, value.value)
                           : sqlite3_bind_null(statement, index);
}

nk_result nk_data_night_result_save(nk_data *data, const nk_data_night_result *record) {
    static const char *sql =
        "INSERT INTO night_result(" NK_NIGHT_COLUMNS ") "
        "SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,"
        "?20,?21,?22,?23,?24,?25,?26,?27,?28 FROM session "
        "WHERE id=?1 AND end_ms IS NOT NULL AND end_ms<=?3 "
        "ON CONFLICT(session_id) DO UPDATE SET "
        "algo_ver=excluded.algo_ver,computed_ms=excluded.computed_ms,quality=excluded.quality,"
        "reasons=excluded.reasons,confidence=excluded.confidence,"
        "stage_confidence=excluded.stage_confidence,valid_min=excluded.valid_min,"
        "tib_min=excluded.tib_min,unknown_min=excluded.unknown_min,tst_min=excluded.tst_min,"
        "sol_min=excluded.sol_min,waso_min=excluded.waso_min,se=excluded.se,"
        "deep_min=excluded.deep_min,light_min=excluded.light_min,wake_min=excluded.wake_min,"
        "snore_min=excluded.snore_min,breath_bpm=excluded.breath_bpm,"
        "awakenings=excluded.awakenings,turns=excluded.turns,score=excluded.score,"
        "score_reference_only=excluded.score_reference_only,onset_ms=excluded.onset_ms,"
        "final_wake_ms=excluded.final_wake_ms,score_parts=excluded.score_parts,"
        "hypnogram=excluded.hypnogram WHERE excluded.computed_ms>=night_result.computed_ms;";

    if (data == NULL || data->database == NULL || record == NULL || !valid(record)) {
        return NK_ERROR_ARGUMENT;
    }
    nk_result result = check_session(data, record);
    if (result != NK_OK) {
        return result;
    }
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }

    if (sqlite3_bind_int64(statement, 1, record->session_id) != SQLITE_OK ||
        bind_text(statement, 2, record->algo_ver) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 3, record->computed_ms) != SQLITE_OK ||
        bind_text(statement, 4, record->quality) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 5, record->reasons) != SQLITE_OK ||
        bind_text(statement, 6, record->confidence) != SQLITE_OK ||
        bind_text(statement, 7, record->stage_confidence) != SQLITE_OK ||
        sqlite3_bind_double(statement, 8, record->valid_min) != SQLITE_OK ||
        sqlite3_bind_double(statement, 9, record->tib_min) != SQLITE_OK ||
        sqlite3_bind_double(statement, 10, record->unknown_min) != SQLITE_OK) {
        result = database_error(data);
    }
    for (int i = 0; i < NK_NIGHT_METRIC_COUNT && result == NK_OK; ++i) {
        nk_optional_double value = record->metrics[i];
        int code = value.has_value ? sqlite3_bind_double(statement, 11 + i, value.value)
                                   : sqlite3_bind_null(statement, 11 + i);
        if (code != SQLITE_OK) {
            result = database_error(data);
        }
    }
    if (result == NK_OK &&
        (bind_int(statement, 20, record->awakenings) != SQLITE_OK ||
         bind_int(statement, 21, record->turns) != SQLITE_OK ||
         bind_int(statement, 22, record->score) != SQLITE_OK ||
         sqlite3_bind_int(statement, 23, record->score_reference_only) != SQLITE_OK ||
         (record->has_sleep_interval ? sqlite3_bind_int64(statement, 24, record->onset_ms)
                                     : sqlite3_bind_null(statement, 24)) != SQLITE_OK ||
         (record->has_sleep_interval ? sqlite3_bind_int64(statement, 25, record->final_wake_ms)
                                     : sqlite3_bind_null(statement, 25)) != SQLITE_OK ||
         bind_text(statement, 26, record->score_parts) != SQLITE_OK ||
         (record->stage_count ? sqlite3_bind_blob(statement, 27, record->hypnogram,
                                                  (int)record->stage_count, SQLITE_TRANSIENT)
                              : sqlite3_bind_null(statement, 27)) != SQLITE_OK ||
         bind_int(statement, 28, record->mood) != SQLITE_OK)) {
        result = database_error(data);
    }
    if (result == NK_OK) {
        if (sqlite3_step(statement) != SQLITE_DONE) {
            result = database_error(data);
        } else if (sqlite3_changes(data->database) != 1) {
            result = report(data, NK_ERROR_ARGUMENT, "Session changed or newer analysis exists");
        }
    }
    return finish(data, statement, result);
}

static int read_text(sqlite3_stmt *statement, int column, char *text, size_t capacity,
                     int optional) {
    if (sqlite3_column_type(statement, column) == SQLITE_NULL) {
        return optional;
    }
    if (sqlite3_column_type(statement, column) != SQLITE_TEXT) {
        return 0;
    }
    const unsigned char *value = sqlite3_column_text(statement, column);
    int bytes = sqlite3_column_bytes(statement, column);
    if (value == NULL || bytes < 0 || (size_t)bytes >= capacity ||
        memchr(value, '\0', (size_t)bytes)) {
        return 0;
    }
    memcpy(text, value, (size_t)bytes);
    text[bytes] = '\0';
    return 1;
}

static int read_integer(sqlite3_stmt *statement, int column, int64_t minimum, int64_t maximum,
                        int64_t *out_value) {
    if (sqlite3_column_type(statement, column) != SQLITE_INTEGER) {
        return 0;
    }
    int64_t value = sqlite3_column_int64(statement, column);
    if (value < minimum || value > maximum) {
        return 0;
    }
    *out_value = value;
    return 1;
}

static int read_double(sqlite3_stmt *statement, int column, nk_optional_double *out_value) {
    int type = sqlite3_column_type(statement, column);
    if (type == SQLITE_NULL) {
        return 1;
    }
    if (type != SQLITE_FLOAT && type != SQLITE_INTEGER) {
        return 0;
    }
    *out_value = (nk_optional_double){1, sqlite3_column_double(statement, column)};
    return isfinite(out_value->value);
}

static int read_record(sqlite3_stmt *statement, nk_data_night_result *record) {
    int64_t reasons, reference;
    if (!read_integer(statement, 0, 1, INT64_MAX, &record->session_id) ||
        !read_integer(statement, 2, 0, INT64_MAX, &record->computed_ms) ||
        !read_integer(statement, 4, 0, UINT_MAX, &reasons) ||
        !read_integer(statement, 22, 0, 1, &reference) ||
        !read_text(statement, 1, record->algo_ver, sizeof(record->algo_ver), 0) ||
        !read_text(statement, 3, record->quality, sizeof(record->quality), 0) ||
        !read_text(statement, 5, record->confidence, sizeof(record->confidence), 1) ||
        !read_text(statement, 6, record->stage_confidence, sizeof(record->stage_confidence), 1) ||
        !read_text(statement, 25, record->score_parts, sizeof(record->score_parts), 1)) {
        return 0;
    }

    record->reasons = (unsigned int)reasons;
    record->score_reference_only = (int)reference;
    nk_optional_double required[3] = {0};
    for (int i = 0; i < 3; ++i) {
        if (!read_double(statement, 7 + i, &required[i]) || !required[i].has_value) {
            return 0;
        }
    }
    record->valid_min = required[0].value;
    record->tib_min = required[1].value;
    record->unknown_min = required[2].value;
    for (int i = 0; i < NK_NIGHT_METRIC_COUNT; ++i) {
        if (!read_double(statement, 10 + i, &record->metrics[i])) {
            return 0;
        }
    }

    nk_optional_int *counts[] = {&record->awakenings, &record->turns, &record->score,
                                 &record->mood};
    const int columns[] = {19, 20, 21, 27};
    for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
        if (sqlite3_column_type(statement, columns[i]) != SQLITE_NULL) {
            int64_t value;
            if (!read_integer(statement, columns[i], 0, INT_MAX, &value)) {
                return 0;
            }
            *counts[i] = (nk_optional_int){1, (int)value};
        }
    }
    if ((sqlite3_column_type(statement, 23) == SQLITE_NULL) !=
        (sqlite3_column_type(statement, 24) == SQLITE_NULL)) {
        return 0;
    }
    if (sqlite3_column_type(statement, 23) != SQLITE_NULL) {
        record->has_sleep_interval = 1;
        if (!read_integer(statement, 23, 0, INT64_MAX, &record->onset_ms) ||
            !read_integer(statement, 24, 0, INT64_MAX, &record->final_wake_ms)) {
            return 0;
        }
    }
    if (sqlite3_column_type(statement, 26) != SQLITE_NULL) {
        int bytes = sqlite3_column_bytes(statement, 26);
        const void *blob = sqlite3_column_blob(statement, 26);
        if (sqlite3_column_type(statement, 26) != SQLITE_BLOB || bytes <= 0 ||
            bytes > NK_NIGHT_STAGE_CAPACITY || blob == NULL) {
            return 0;
        }
        record->stage_count = (size_t)bytes;
        memcpy(record->hypnogram, blob, record->stage_count);
    }
    return sqlite3_column_int(statement, 28) == 1 && valid(record);
}

nk_result nk_data_night_result_get(nk_data *data, int64_t session_id,
                                   nk_data_night_result *out_record, int *out_found) {
    static const char *sql =
        "SELECT " NK_NIGHT_COLUMNS ",CASE WHEN score_parts IS NULL THEN 1 "
        "WHEN json_valid(score_parts) THEN json_type(score_parts)='object' ELSE 0 END "
        "FROM night_result WHERE session_id=?1;";

    if (data == NULL || data->database == NULL || session_id <= 0 || out_record == NULL ||
        out_found == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }

    nk_result result = NK_OK;
    nk_data_night_result record = {0};
    int found = 0;
    if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step = sqlite3_step(statement);
        if (step == SQLITE_ROW) {
            found = 1;
            if (!read_record(statement, &record)) {
                result = sqlite3_errcode(data->database) == SQLITE_NOMEM
                             ? database_error(data)
                             : report(data, NK_ERROR_FORMAT, "Invalid stored analysis result");
            }
        } else if (step != SQLITE_DONE) {
            result = database_error(data);
        }
    }
    result = finish(data, statement, result);
    if (result == NK_OK) {
        if (found) {
            *out_record = record;
        }
        *out_found = found;
    }
    return result;
}
