#include "data_night_history.h"

#include "data_internal.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nk_result report(nk_data *data, nk_result result, const char *message) {
    /* 診断文だけは切り詰めを許容する。履歴の内容は切り詰めない。 */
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

static int date_text(sqlite3_stmt *statement, int column, char out[11]) {
    if (sqlite3_column_type(statement, column) != SQLITE_TEXT) {
        return 0;
    }
    const unsigned char *text = sqlite3_column_text(statement, column);
    int bytes = sqlite3_column_bytes(statement, column);
    if (text == NULL || bytes != 10 || memchr(text, '\0', 10) != NULL) {
        return 0;
    }
    memcpy(out, text, 10);
    out[10] = '\0';
    return 1;
}

static nk_result read_anchor(nk_data *data, nk_data_night_history *history, int64_t *out_end) {
    static const char *sql =
        "WITH anchor AS (SELECT start_ms,end_ms,tz_min,"
        "CASE WHEN night_date IS NULL OR night_date='' THEN "
        "date(end_ms/1000,'unixepoch',printf('%+d minutes',tz_min)) ELSE night_date END AS day "
        "FROM session WHERE id=?1) SELECT start_ms,end_ms,tz_min,day,"
        "date(day,'+0 days')=day AND day GLOB "
        "'[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]' "
        "AND substr(day,1,4) BETWEEN '0001' AND '9999' FROM anchor;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_result result = NK_OK;
    if (sqlite3_bind_int64(statement, 1, history->anchor_session_id) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step = sqlite3_step(statement);
        int64_t start, end, tz;
        if (step == SQLITE_DONE) {
            result = report(data, NK_ERROR_ARGUMENT, "Session not found");
        } else if (step != SQLITE_ROW) {
            result = database_error(data);
        } else if (sqlite3_column_type(statement, 1) == SQLITE_NULL) {
            result = report(data, NK_ERROR_ALREADY_RUNNING, "Session is still running");
        } else if (!integer(statement, 0, 0, INT64_MAX, &start) ||
                   !integer(statement, 1, start, INT64_MAX, &end) ||
                   !integer(statement, 2, -840, 840, &tz) ||
                   !date_text(statement, 3, history->anchor_date) ||
                   sqlite3_column_int(statement, 4) != 1) {
            result = report(data, NK_ERROR_FORMAT, "Invalid anchor session");
        } else {
            *out_end = end;
        }
    }
    return finish(data, statement, result);
}

static nk_result load_night(nk_data *data, const char *algo_ver, int64_t session_id,
                            nk_data_history_night *night) {
    int found = 0;
    nk_result result = nk_data_night_result_get(data, session_id, &night->result, &found);
    if (result != NK_OK) {
        return result;
    }
    if (!found || strcmp(night->result.algo_ver, algo_ver) != 0) {
        return report(data, NK_ERROR_FORMAT, "History analysis was not found");
    }
    result = nk_data_measurement_load(data, session_id, &night->measurement);
    if (result != NK_OK) {
        return result;
    }
    const nk_data_night_result *record = &night->result;
    const nk_data_measurement *measurement = night->measurement;
    int failed = strcmp(record->quality, "FAILED") == 0;
    if (record->computed_ms < measurement->end_ms ||
        record->stage_count != (failed ? 0 : measurement->epoch_count) ||
        (record->has_sleep_interval && (record->onset_ms < measurement->start_ms ||
                                        record->final_wake_ms > measurement->end_ms))) {
        return report(data, NK_ERROR_FORMAT, "Analysis does not match measurement");
    }
    return NK_OK;
}

static nk_result read_nights(nk_data *data, const char *algo_ver, int64_t end_ms,
                             nk_data_night_history *history) {
    static const char *sql =
        "WITH dated AS (SELECT id,end_ms,CASE WHEN night_date IS NULL OR night_date='' THEN "
        "date(end_ms/1000,'unixepoch',printf('%+d minutes',tz_min)) ELSE night_date END AS day "
        "FROM session WHERE end_ms<?2 OR (end_ms=?2 AND id<=?4)), "
        "valid_dates AS (SELECT * FROM dated WHERE day<=?1 AND length(day)=10 AND "
        "day GLOB '[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]' AND "
        "date(day,'+0 days')=day AND substr(day,1,4) BETWEEN '0001' AND '9999'), "
        "representatives AS (SELECT d.id,d.day FROM valid_dates d WHERE NOT EXISTS ("
        "SELECT 1 FROM valid_dates newer WHERE newer.day=d.day AND "
        "(newer.end_ms>d.end_ms OR (newer.end_ms=d.end_ms AND newer.id>d.id)))), "
        "eligible AS (SELECT r.id,r.day FROM representatives r JOIN night_result n "
        "ON n.session_id=r.id AND n.algo_ver=?3 ORDER BY r.day DESC LIMIT 14) "
        "SELECT e.id,e.day,CAST(julianday(?1)-julianday(e.day) AS INTEGER),s.total "
        "FROM (SELECT COUNT(*) AS total FROM representatives) s "
        "LEFT JOIN eligible e ON 1=1 ORDER BY e.day DESC;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_result result = NK_OK;
    if (sqlite3_bind_text(statement, 1, history->anchor_date, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 2, end_ms) != SQLITE_OK ||
        sqlite3_bind_text(statement, 3, algo_ver, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 4, history->anchor_session_id) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step;
        while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
            int64_t total, id, ago;
            if (!integer(statement, 3, 0, INT_MAX, &total)) {
                result = report(data, NK_ERROR_FORMAT, "Invalid recorded night count");
                break;
            }
            history->recorded_nights = (int)total;
            if (sqlite3_column_type(statement, 0) == SQLITE_NULL) {
                continue;
            }
            if (history->night_count >= NK_DATA_NIGHT_HISTORY_CAPACITY ||
                !integer(statement, 0, 1, INT64_MAX, &id) ||
                !integer(statement, 2, 0, INT_MAX, &ago)) {
                result = report(data, NK_ERROR_FORMAT, "Invalid history entry");
                break;
            }
            nk_data_history_night *night = &history->nights[history->night_count];
            if (!date_text(statement, 1, night->night_date) ||
                (history->night_count &&
                 ago <= history->nights[history->night_count - 1].days_ago)) {
                result = report(data, NK_ERROR_FORMAT, "Invalid history date order");
                break;
            }
            night->days_ago = (int)ago;
            /* 途中で失敗しても、この夜に確保した計測データをfree関数で解放できるよう先に数える。 */
            ++history->night_count;
            result = load_night(data, algo_ver, id, night);
            if (result != NK_OK) {
                break;
            }
        }
        if (step != SQLITE_DONE && result == NK_OK) {
            result = database_error(data);
        }
    }
    return finish(data, statement, result);
}

void nk_data_night_history_free(nk_data_night_history *history) {
    if (history != NULL) {
        for (size_t i = 0; i < history->night_count; ++i) {
            nk_data_measurement_free(history->nights[i].measurement);
        }
        free(history);
    }
}

nk_result nk_data_night_history_load(nk_data *data, int64_t session_id, const char *algo_ver,
                                     nk_data_night_history **out_history) {
    if (data == NULL || data->database == NULL || session_id <= 0 || algo_ver == NULL ||
        algo_ver[0] == '\0' || strlen(algo_ver) >= NK_NIGHT_ALGO_CAPACITY || out_history == NULL ||
        *out_history != NULL) {
        return NK_ERROR_ARGUMENT;
    }
    int owns_transaction = sqlite3_get_autocommit(data->database);
    if (owns_transaction && sqlite3_exec(data->database, "BEGIN;", NULL, NULL, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_data_night_history *history = calloc(1, sizeof(*history));
    nk_result result = NK_OK;
    int64_t end_ms = 0;
    if (history == NULL) {
        result = report(data, NK_ERROR_MEMORY, "Could not allocate night history");
    } else {
        history->anchor_session_id = session_id;
        result = read_anchor(data, history, &end_ms);
        if (result == NK_OK) {
            result = read_nights(data, algo_ver, end_ms, history);
        }
    }
    if (owns_transaction) {
        if (result == NK_OK &&
            sqlite3_exec(data->database, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
            result = database_error(data);
        }
        if (result != NK_OK &&
            sqlite3_exec(data->database, "ROLLBACK;", NULL, NULL, NULL) != SQLITE_OK) {
            result = database_error(data);
        }
    }
    if (result != NK_OK) {
        nk_data_night_history_free(history);
        return result;
    }
    *out_history = history;
    data->last_error[0] = '\0';
    return NK_OK;
}
