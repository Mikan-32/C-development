#include "data_onset_history.h"

#include "data_internal.h"
#include "data_night_result.h"

#include <stdio.h>
#include <string.h>

#define NK_DATA_HISTORY_DAY_MS INT64_C(86400000)

static nk_result report(nk_data *data, nk_result result, const char *message) {
    /* 診断文だけは切り詰めを許容する。履歴の内容は切り詰めない。 */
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

static int text(sqlite3_stmt *statement, int column, char *out, size_t capacity) {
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

static int valid_anchor(sqlite3_stmt *statement) {
    int64_t start, end, tz;
    char day[11];
    return integer(statement, 0, 0, INT64_MAX, &start) &&
           integer(statement, 1, start, INT64_MAX, &end) && integer(statement, 2, -840, 840, &tz) &&
           text(statement, 3, day, sizeof(day)) && date_valid(day);
}

static nk_result read_day(nk_data *data, sqlite3_stmt *statement, nk_data_onset_day *out) {
    if (sqlite3_column_type(statement, 6) == SQLITE_NULL) {
        return NK_OK;
    }
    int64_t start, end, tz;
    if (!integer(statement, 6, 1, INT64_MAX, &out->session_id) ||
        !integer(statement, 7, 0, INT64_MAX, &start) ||
        !integer(statement, 8, start, INT64_MAX, &end) || !integer(statement, 9, -840, 840, &tz)) {
        return report(data, NK_ERROR_FORMAT, "Invalid history session");
    }
    if (sqlite3_column_type(statement, 10) == SQLITE_NULL) {
        return NK_OK;
    }
    if (!text(statement, 11, out->quality, sizeof(out->quality)) ||
        (strcmp(out->quality, "OK") && strcmp(out->quality, "INSUFFICIENT") &&
         strcmp(out->quality, "FAILED"))) {
        return report(data, NK_ERROR_FORMAT, "Invalid history quality");
    }
    int missing_onset = sqlite3_column_type(statement, 12) == SQLITE_NULL;
    int missing_wake = sqlite3_column_type(statement, 13) == SQLITE_NULL;
    if (missing_onset != missing_wake) {
        return report(data, NK_ERROR_FORMAT, "Incomplete history sleep interval");
    }
    if (missing_onset) {
        return NK_OK;
    }
    int64_t onset, wake;
    if (strcmp(out->quality, "FAILED") == 0 || !integer(statement, 12, start, end, &onset) ||
        !integer(statement, 13, onset, end, &wake)) {
        return report(data, NK_ERROR_FORMAT, "Invalid history sleep interval");
    }
    /* 先に日単位の余りを取り、大きいUTC時刻でも加算をオーバーフローさせない。 */
    int64_t local = (onset % NK_DATA_HISTORY_DAY_MS + tz * 60000) % NK_DATA_HISTORY_DAY_MS;
    if (local < 0) {
        local += NK_DATA_HISTORY_DAY_MS;
    }
    out->onset_clock_min = (nk_optional_double){1, (double)local / 60000.0};
    return NK_OK;
}

nk_result nk_data_onset_history_get(nk_data *data, int64_t session_id, const char *algo_ver,
                                    nk_data_onset_day out_days[NK_DATA_ONSET_HISTORY_DAYS]) {
    if (data == NULL || data->database == NULL || session_id <= 0 || algo_ver == NULL ||
        algo_ver[0] == '\0' || strlen(algo_ver) >= NK_NIGHT_ALGO_CAPACITY || out_days == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    /* 1つのSELECTで、起床日と7日分の代表計測を同じスナップショットから読む。 */
    static const char *sql =
        "WITH RECURSIVE anchor AS ("
        "SELECT id,start_ms,end_ms,tz_min,CASE WHEN night_date IS NULL OR night_date='' "
        "THEN date(end_ms/1000,'unixepoch',printf('%+d minutes',tz_min)) "
        "ELSE night_date END AS day FROM session WHERE id=?1), "
        "days(ago,day) AS (SELECT 1,date(day,'-1 day') FROM anchor UNION ALL "
        "SELECT ago+1,date(day,'-1 day') FROM days WHERE ago<7) "
        "SELECT a.start_ms,a.end_ms,a.tz_min,a.day,d.ago,d.day,"
        "s.id,s.start_ms,s.end_ms,s.tz_min,n.session_id,n.quality,n.onset_ms,n.final_wake_ms "
        "FROM anchor a CROSS JOIN days d LEFT JOIN session s ON s.id=("
        "SELECT candidate.id FROM session candidate WHERE "
        "(CASE WHEN candidate.night_date IS NULL OR candidate.night_date='' "
        "THEN date(candidate.end_ms/1000,'unixepoch',printf('%+d minutes',candidate.tz_min)) "
        "ELSE candidate.night_date END)=d.day "
        "AND candidate.end_ms IS NOT NULL AND candidate.end_ms<=a.end_ms AND candidate.id!=a.id "
        "ORDER BY candidate.end_ms DESC,candidate.id DESC LIMIT 1) "
        "LEFT JOIN night_result n ON n.session_id=s.id AND n.algo_ver=?2 ORDER BY d.ago;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_result result = NK_OK;
    nk_data_onset_day days[NK_DATA_ONSET_HISTORY_DAYS] = {0};
    size_t count = 0;
    if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK ||
        sqlite3_bind_text(statement, 2, algo_ver, -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step;
        while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
            int64_t ago;
            char day[11];
            if (sqlite3_column_type(statement, 1) == SQLITE_NULL) {
                result = report(data, NK_ERROR_ALREADY_RUNNING, "Session is still running");
            } else if (!valid_anchor(statement) || count >= NK_DATA_ONSET_HISTORY_DAYS ||
                       !integer(statement, 4, 1, NK_DATA_ONSET_HISTORY_DAYS, &ago) ||
                       ago != (int64_t)count + 1 || !text(statement, 5, day, sizeof(day)) ||
                       !date_valid(day)) {
                result = report(data, NK_ERROR_FORMAT, "Invalid history date");
            } else {
                result = read_day(data, statement, &days[count]);
            }
            if (result != NK_OK) {
                break;
            }
            ++count;
        }
        if (step != SQLITE_DONE && result == NK_OK) {
            result = database_error(data);
        }
        if (result == NK_OK && count != NK_DATA_ONSET_HISTORY_DAYS) {
            result = report(data, count == 0 ? NK_ERROR_ARGUMENT : NK_ERROR_FORMAT,
                            "Session not found or incomplete history");
        }
    }
    if (sqlite3_errcode(data->database) == SQLITE_NOMEM) {
        result = database_error(data);
    }
    if (sqlite3_finalize(statement) != SQLITE_OK && result == NK_OK) {
        result = database_error(data);
    }
    if (result == NK_OK) {
        memcpy(out_days, days, sizeof(days));
        data->last_error[0] = '\0';
    }
    return result;
}
