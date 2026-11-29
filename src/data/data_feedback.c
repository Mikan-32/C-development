#include "data_feedback.h"

#include "data_internal.h"

#include <stdio.h>
#include <string.h>

static nk_result report(nk_data *data, nk_result result, const char *message) {
    /* 診断文だけは切り詰めを許容する。保存するJSONは切り詰めない。 */
    (void)snprintf(data->last_error, sizeof(data->last_error), "%s", message);
    return result;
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

static int text_valid(const char *text, size_t size) {
    return memchr(text, '\0', size) != NULL;
}

static int date_valid(const char text[11]) {
    if (text[10] != '\0' || text[4] != '-' || text[7] != '-') {
        return 0;
    }
    int number[3] = {0};
    int part = 0;
    for (int i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            ++part;
        } else if (text[i] < '0' || text[i] > '9') {
            return 0;
        } else {
            number[part] = number[part] * 10 + text[i] - '0';
        }
    }
    int year = number[0];
    int month = number[1];
    int day = number[2];
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1 || month < 1 || month > 12 || day < 1) {
        return 0;
    }
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[month - 1] + (month == 2 && leap);
}

static int valid(const nk_data_feedback *record) {
    return record->session_id > 0 && date_valid(record->night_date) && record->rule >= 1 &&
           record->rule <= NK_DATA_FEEDBACK_RULES &&
           (record->rule == 11 ? record->variant >= 1 && record->variant <= 3
                               : record->variant == 0) &&
           text_valid(record->algo_ver, sizeof(record->algo_ver)) && record->algo_ver[0] &&
           record->generated_ms >= 0 &&
           text_valid(record->values_json, sizeof(record->values_json)) && record->values_json[0] &&
           text_valid(record->message_json, sizeof(record->message_json)) &&
           record->message_json[0] &&
           text_valid(record->action_json, sizeof(record->action_json)) &&
           (record->is_fallback == 0 || (record->is_fallback == 1 && record->rule == 9));
}

static void rule_text(int rule, char text[6]) {
    /* 呼び出し元で1〜13を検証済み。固定長のFB-xxを作る。 */
    memcpy(text, "FB-00", 6);
    text[3] = (char)('0' + rule / 10);
    text[4] = (char)('0' + rule % 10);
}

static int parse_rule(const unsigned char *text, int size) {
    if (text == NULL || size != 5 || memcmp(text, "FB-", 3) != 0 || text[3] < '0' ||
        text[3] > '1' || text[4] < '0' || text[4] > '9') {
        return 0;
    }
    int rule = (text[3] - '0') * 10 + text[4] - '0';
    return rule >= 1 && rule <= NK_DATA_FEEDBACK_RULES ? rule : 0;
}

static nk_result check_parent(nk_data *data, const nk_data_feedback *record) {
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, "SELECT end_ms FROM session WHERE id=?1;", -1,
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
        } else if (sqlite3_column_type(statement, 0) == SQLITE_NULL) {
            result =
                report(data, NK_ERROR_ALREADY_RUNNING, "Stop recording before saving feedback");
        } else if (sqlite3_column_type(statement, 0) != SQLITE_INTEGER ||
                   sqlite3_column_int64(statement, 0) < 0) {
            result = report(data, NK_ERROR_FORMAT, "Invalid session end time");
        } else if (record->generated_ms < sqlite3_column_int64(statement, 0)) {
            result = report(data, NK_ERROR_ARGUMENT, "Feedback predates session end");
        }
    }
    return finish(data, statement, result);
}

nk_result nk_data_feedback_save(nk_data *data, const nk_data_feedback *record) {
    if (data == NULL || data->database == NULL || record == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (!valid(record)) {
        return report(data, NK_ERROR_ARGUMENT, "Invalid feedback");
    }
    nk_result result = check_parent(data, record);
    if (result != NK_OK) {
        return result;
    }
    static const char *sql =
        "INSERT INTO feedback(session_id,night_date,rule_id,variant,algo_ver,generated_ms,"
        "values_json,message_json,action_json,is_fallback) "
        "SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?9,?10 FROM session "
        "WHERE id=?1 AND end_ms IS NOT NULL AND end_ms<=?6 "
        "ON CONFLICT(session_id,rule_id) DO UPDATE SET "
        "night_date=excluded.night_date,variant=excluded.variant,algo_ver=excluded.algo_ver,"
        "generated_ms=excluded.generated_ms,values_json=excluded.values_json,"
        "message_json=excluded.message_json,action_json=excluded.action_json,"
        "is_fallback=excluded.is_fallback WHERE excluded.generated_ms>=feedback.generated_ms;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    char rule[6];
    rule_text(record->rule, rule);
    if (sqlite3_bind_int64(statement, 1, record->session_id) != SQLITE_OK ||
        sqlite3_bind_text(statement, 2, record->night_date, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(statement, 3, rule, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int(statement, 4, record->variant) != SQLITE_OK ||
        sqlite3_bind_text(statement, 5, record->algo_ver, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 6, record->generated_ms) != SQLITE_OK ||
        sqlite3_bind_text(statement, 7, record->values_json, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(statement, 8, record->message_json, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        (record->action_json[0]
             ? sqlite3_bind_text(statement, 9, record->action_json, -1, SQLITE_TRANSIENT)
             : sqlite3_bind_null(statement, 9)) != SQLITE_OK ||
        sqlite3_bind_int(statement, 10, record->is_fallback) != SQLITE_OK ||
        sqlite3_step(statement) != SQLITE_DONE) {
        result = database_error(data);
    } else if (sqlite3_changes(data->database) != 1) {
        result = report(data, NK_ERROR_ARGUMENT, "Stale feedback or session not found");
    }
    return finish(data, statement, result);
}

static int read_text(sqlite3_stmt *statement, int column, char *out, size_t capacity,
                     int nullable) {
    if (nullable && sqlite3_column_type(statement, column) == SQLITE_NULL) {
        out[0] = '\0';
        return 1;
    }
    if (sqlite3_column_type(statement, column) != SQLITE_TEXT) {
        return 0;
    }
    const unsigned char *text = sqlite3_column_text(statement, column);
    int size = sqlite3_column_bytes(statement, column);
    if (text == NULL || size < 0 || (size_t)size >= capacity ||
        memchr(text, '\0', (size_t)size) != NULL) {
        return 0;
    }
    memcpy(out, text, (size_t)size);
    out[size] = '\0';
    return 1;
}

static int read_time(sqlite3_stmt *statement, int column, nk_data_feedback_time *out) {
    if (sqlite3_column_type(statement, column) == SQLITE_NULL) {
        *out = (nk_data_feedback_time){0};
        return 1;
    }
    if (sqlite3_column_type(statement, column) != SQLITE_INTEGER ||
        sqlite3_column_int64(statement, column) < 0) {
        return 0;
    }
    *out = (nk_data_feedback_time){1, sqlite3_column_int64(statement, column)};
    return 1;
}

static int read_state(sqlite3_stmt *statement, int start, nk_data_feedback_state *out) {
    return read_time(statement, start, &out->shown) &&
           read_time(statement, start + 1, &out->closed) &&
           read_time(statement, start + 2, &out->applied);
}

nk_result nk_data_feedback_get(nk_data *data, int64_t session_id, int rule,
                               nk_data_feedback *out_record, nk_data_feedback_state *out_state,
                               int *out_found) {
    if (data == NULL || data->database == NULL || session_id <= 0 || rule < 1 ||
        rule > NK_DATA_FEEDBACK_RULES || out_record == NULL || out_state == NULL ||
        out_found == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    static const char *sql =
        "SELECT night_date,variant,algo_ver,generated_ms,values_json,message_json,action_json,"
        "is_fallback,shown_ms,closed_ms,applied_ms, "
        "CASE WHEN json_valid(values_json) AND json_valid(message_json) "
        "AND (action_json IS NULL OR json_valid(action_json)) THEN "
        "json_type(values_json)='object' AND json_type(message_json)='object' AND "
        "(action_json IS NULL OR json_type(action_json)='object') ELSE 0 END "
        "FROM feedback WHERE session_id=?1 AND rule_id=?2;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    char name[6];
    rule_text(rule, name);
    nk_result result = NK_OK;
    nk_data_feedback record = {.session_id = session_id, .rule = rule};
    nk_data_feedback_state state = {0};
    int found = 0;
    if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK ||
        sqlite3_bind_text(statement, 2, name, -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step = sqlite3_step(statement);
        if (step == SQLITE_ROW) {
            found = 1;
            int64_t variant = sqlite3_column_int64(statement, 1);
            int64_t fallback = sqlite3_column_int64(statement, 7);
            if (sqlite3_column_type(statement, 1) != SQLITE_INTEGER || variant < 0 || variant > 3 ||
                sqlite3_column_type(statement, 3) != SQLITE_INTEGER ||
                sqlite3_column_type(statement, 7) != SQLITE_INTEGER || fallback < 0 ||
                fallback > 1 ||
                !read_text(statement, 0, record.night_date, sizeof(record.night_date), 0) ||
                !read_text(statement, 2, record.algo_ver, sizeof(record.algo_ver), 0) ||
                !read_text(statement, 4, record.values_json, sizeof(record.values_json), 0) ||
                !read_text(statement, 5, record.message_json, sizeof(record.message_json), 0) ||
                !read_text(statement, 6, record.action_json, sizeof(record.action_json), 1) ||
                !read_state(statement, 8, &state) || sqlite3_column_int(statement, 11) != 1) {
                result = report(data, NK_ERROR_FORMAT, "Invalid stored feedback");
            } else {
                record.variant = (int)variant;
                record.is_fallback = (int)fallback;
                record.generated_ms = sqlite3_column_int64(statement, 3);
                if (!valid(&record)) {
                    result = report(data, NK_ERROR_FORMAT, "Invalid stored feedback fields");
                }
            }
            if (sqlite3_errcode(data->database) == SQLITE_NOMEM) {
                result = database_error(data);
            }
        } else if (step != SQLITE_DONE) {
            result = database_error(data);
        }
    }
    result = finish(data, statement, result);
    if (result == NK_OK) {
        if (found) {
            *out_record = record;
            *out_state = state;
        }
        *out_found = found;
    }
    return result;
}

static nk_result mark_feedback(nk_data *data, int64_t session_id, int rule,
                               nk_data_feedback_operation operation, int64_t at_ms,
                               int current_only, int64_t expected_generated_ms) {
    if (data == NULL || data->database == NULL || session_id <= 0 || rule < 1 ||
        rule > NK_DATA_FEEDBACK_RULES || operation < NK_DATA_FEEDBACK_SHOWN ||
        operation > NK_DATA_FEEDBACK_APPLIED || at_ms < 0 || expected_generated_ms < 0) {
        return NK_ERROR_ARGUMENT;
    }
    static const char *sql[] = {
        "UPDATE feedback SET shown_ms=MAX(COALESCE(shown_ms,?3),?3) "
        "WHERE session_id=?1 AND rule_id=?2 AND generated_ms<=?3 "
        "AND (?4=0 OR (generated_ms=?5 AND json_type(values_json,'$.selected')='true'));",
        "UPDATE feedback SET closed_ms=MAX(COALESCE(closed_ms,?3),?3) "
        "WHERE session_id=?1 AND rule_id=?2 AND generated_ms<=?3 AND shown_ms<=?3 "
        "AND (?4=0 OR (generated_ms=?5 AND json_type(values_json,'$.selected')='true'));",
        "UPDATE feedback SET applied_ms=MAX(COALESCE(applied_ms,?3),?3) "
        "WHERE session_id=?1 AND rule_id=?2 AND generated_ms<=?3 AND shown_ms<=?3 "
        "AND (?4=0 OR (generated_ms=?5 AND json_type(values_json,'$.selected')='true'));"};
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql[operation], -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    char name[6];
    rule_text(rule, name);
    nk_result result = NK_OK;
    if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK ||
        sqlite3_bind_text(statement, 2, name, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 3, at_ms) != SQLITE_OK ||
        sqlite3_bind_int(statement, 4, current_only) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 5, expected_generated_ms) != SQLITE_OK ||
        sqlite3_step(statement) != SQLITE_DONE) {
        result = database_error(data);
    } else if (sqlite3_changes(data->database) != 1) {
        result = report(data, NK_ERROR_ARGUMENT, "Feedback not found or invalid operation time");
    }
    return finish(data, statement, result);
}

nk_result nk_data_feedback_mark(nk_data *data, int64_t session_id, int rule,
                                nk_data_feedback_operation operation, int64_t at_ms) {
    return mark_feedback(data, session_id, rule, operation, at_ms, 0, 0);
}

nk_result nk_data_feedback_mark_current(nk_data *data, int64_t session_id, int rule,
                                        int64_t expected_generated_ms,
                                        nk_data_feedback_operation operation, int64_t at_ms) {
    return mark_feedback(data, session_id, rule, operation, at_ms, 1, expected_generated_ms);
}

nk_result nk_data_feedback_can_show(nk_data *data, int64_t session_id, int rule,
                                    int64_t expected_generated_ms, int *out_can_show) {
    if (data == NULL || data->database == NULL || session_id <= 0 || rule < 1 ||
        rule > NK_DATA_FEEDBACK_RULES || expected_generated_ms < 0 || out_can_show == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    static const char *sql =
        "SELECT generated_ms=?3 AND json_type(values_json,'$.selected')='true' AND "
        "(closed_ms IS NULL OR (typeof(closed_ms)='integer' AND closed_ms>=0 AND "
        "closed_ms<generated_ms)) FROM feedback WHERE session_id=?1 AND rule_id=?2;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    char name[6];
    rule_text(rule, name);
    nk_result result = NK_OK;
    int can_show = 0;
    if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK ||
        sqlite3_bind_text(statement, 2, name, -1, SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 3, expected_generated_ms) != SQLITE_OK) {
        result = database_error(data);
    } else {
        int step = sqlite3_step(statement);
        if (step == SQLITE_ROW) {
            can_show = sqlite3_column_int(statement, 0) == 1;
        } else if (step != SQLITE_DONE) {
            result = database_error(data);
        }
    }
    result = finish(data, statement, result);
    if (result == NK_OK) {
        *out_can_show = can_show;
    }
    return result;
}

nk_result nk_data_feedback_history(nk_data *data,
                                   nk_data_feedback_state out_history[NK_DATA_FEEDBACK_RULES]) {
    if (data == NULL || data->database == NULL || out_history == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    /* 集約前の不正な時刻も検出する。MAXだけでは文字列や負数が隠れる場合がある。 */
    static const char *sql =
        "SELECT rule_id,MAX(shown_ms),MAX(closed_ms),MAX(applied_ms), "
        "MAX(CASE WHEN (shown_ms IS NOT NULL AND (typeof(shown_ms)!='integer' OR shown_ms<0)) OR "
        "(closed_ms IS NOT NULL AND (typeof(closed_ms)!='integer' OR closed_ms<0)) OR "
        "(applied_ms IS NOT NULL AND (typeof(applied_ms)!='integer' OR applied_ms<0)) "
        "THEN 1 ELSE 0 END) FROM feedback GROUP BY rule_id;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_data_feedback_state history[NK_DATA_FEEDBACK_RULES] = {0};
    nk_result result = NK_OK;
    int step;
    while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
        int rule = 0;
        if (sqlite3_column_type(statement, 0) == SQLITE_TEXT) {
            const unsigned char *text = sqlite3_column_text(statement, 0);
            int size = sqlite3_column_bytes(statement, 0);
            rule = parse_rule(text, size);
        }
        if (rule == 0 || sqlite3_column_int(statement, 4) != 0 ||
            !read_state(statement, 1, &history[rule - 1])) {
            result = report(data, NK_ERROR_FORMAT, "Invalid feedback history");
            break;
        }
    }
    if (step != SQLITE_DONE && result == NK_OK) {
        result = database_error(data);
    }
    if (sqlite3_errcode(data->database) == SQLITE_NOMEM) {
        result = database_error(data);
    }
    result = finish(data, statement, result);
    if (result == NK_OK) {
        memcpy(out_history, history, sizeof(history));
    }
    return result;
}

static nk_result select_batch_rows(nk_data *data, int64_t session_id, int64_t generated_ms,
                                   const char *rule, int selected) {
    static const char *sql =
        "UPDATE feedback SET values_json=json_set(values_json,'$.selected',json(?4)),"
        "generated_ms=?2 WHERE session_id=?1 AND (?3 IS NULL OR rule_id=?3) RETURNING values_json;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK) {
        return database_error(data);
    }
    nk_result result = NK_OK;
    if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK ||
        sqlite3_bind_int64(statement, 2, generated_ms) != SQLITE_OK ||
        (rule ? sqlite3_bind_text(statement, 3, rule, -1, SQLITE_TRANSIENT)
              : sqlite3_bind_null(statement, 3)) != SQLITE_OK ||
        sqlite3_bind_text(statement, 4, selected ? "true" : "false", -1, SQLITE_STATIC) !=
            SQLITE_OK) {
        result = database_error(data);
    } else {
        int step;
        while ((step = sqlite3_step(statement)) == SQLITE_ROW) {
            if (sqlite3_column_bytes(statement, 0) >= NK_DATA_FEEDBACK_VALUES_CAPACITY) {
                result = report(data, NK_ERROR_FORMAT, "Feedback metadata is too long");
                break;
            }
        }
        if (step != SQLITE_DONE && result == NK_OK) {
            result = database_error(data);
        }
    }
    return finish(data, statement, result);
}

nk_result nk_data_feedback_replace(nk_data *data, int64_t session_id, int64_t generated_ms,
                                   const nk_data_feedback *records, size_t count) {
    if (data == NULL || data->database == NULL || session_id <= 0 || generated_ms < 0 ||
        count > 5 || (count && records == NULL)) {
        return NK_ERROR_ARGUMENT;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!valid(&records[i]) || records[i].session_id != session_id ||
            records[i].generated_ms != generated_ms) {
            return NK_ERROR_ARGUMENT;
        }
        for (size_t j = 0; j < i; ++j) {
            if (records[i].rule == records[j].rule) {
                return NK_ERROR_ARGUMENT;
            }
        }
    }
    if (sqlite3_exec(data->database, "SAVEPOINT nk_feedback_replace;", NULL, NULL, NULL) !=
        SQLITE_OK) {
        return database_error(data);
    }
    nk_data_feedback parent = {.session_id = session_id, .generated_ms = generated_ms};
    nk_result result = check_parent(data, &parent);
    sqlite3_stmt *statement = NULL;
    if (result == NK_OK) {
        if (sqlite3_prepare_v2(
                data->database,
                "SELECT COUNT(*) FROM feedback WHERE session_id=?1 AND generated_ms>?2;", -1,
                &statement, NULL) != SQLITE_OK) {
            result = database_error(data);
        } else {
            if (sqlite3_bind_int64(statement, 1, session_id) != SQLITE_OK ||
                sqlite3_bind_int64(statement, 2, generated_ms) != SQLITE_OK ||
                sqlite3_step(statement) != SQLITE_ROW) {
                result = database_error(data);
            } else if (sqlite3_column_int64(statement, 0) != 0) {
                result = report(data, NK_ERROR_ARGUMENT, "Stale feedback batch");
            }
            result = finish(data, statement, result);
        }
    }
    if (result == NK_OK) {
        result = select_batch_rows(data, session_id, generated_ms, NULL, 0);
    }
    for (size_t i = 0; i < count && result == NK_OK; ++i) {
        result = nk_data_feedback_save(data, &records[i]);
        if (result == NK_OK) {
            char rule[6];
            rule_text(records[i].rule, rule);
            result = select_batch_rows(data, session_id, generated_ms, rule, 1);
        }
    }
    if (result == NK_OK && sqlite3_exec(data->database, "RELEASE nk_feedback_replace;", NULL, NULL,
                                        NULL) != SQLITE_OK) {
        result = database_error(data);
    }
    if (result != NK_OK) {
        char error[NK_DATA_ERROR_SIZE];
        memcpy(error, data->last_error, sizeof(error));
        if (sqlite3_exec(data->database,
                         "ROLLBACK TO nk_feedback_replace; RELEASE nk_feedback_replace;", NULL,
                         NULL, NULL) != SQLITE_OK) {
            return database_error(data);
        }
        memcpy(data->last_error, error, sizeof(error));
    }
    return result;
}
