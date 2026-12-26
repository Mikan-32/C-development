#include "data_alarm_settings.h"

#include "data_internal.h"

#include <limits.h>
#include <stdio.h>

/* 失敗の内容を、既存のDBエラー取得APIから読めるように残す。 */
static nk_result report(nk_data *data, nk_result result, const char *message) {
    (void)snprintf(data->last_error, sizeof(data->last_error), "%s", message);
    return result;
}

/* SQLiteが返したエラーを、アプリのDBエラーに変換する。 */
static nk_result database_error(nk_data *data) {
    return report(data, NK_ERROR_DATABASE, sqlite3_errmsg(data->database));
}

/* SQL文を解放する。すでに失敗している場合は、最初のエラーを優先する。 */
static nk_result finish(nk_data *data, sqlite3_stmt *statement, nk_result result) {
    int code = sqlite3_finalize(statement);
    if (code != SQLITE_OK && result == NK_OK)
        result = database_error(data);
    if (result == NK_OK)
        data->last_error[0] = '\0';
    return result;
}

/* SQLの整数を、Cのintに収まる場合だけ取り出す。 */
static bool read_int(sqlite3_stmt *statement, int column, int *out_value) {
    if (sqlite3_column_type(statement, column) != SQLITE_INTEGER)
        return false;
    sqlite3_int64 value = sqlite3_column_int64(statement, column);
    if (value < INT_MIN || value > INT_MAX)
        return false;
    *out_value = (int)value;
    return true;
}

/* 保存済みの全項目を確認し、正常な値をそろえてから出力を書き換える。 */
nk_result nk_data_alarm_settings_load(nk_data *data, nk_alarm_settings *out_settings) {
    if (data == NULL || data->database == NULL || out_settings == NULL)
        return NK_ERROR_ARGUMENT;
    static const char *sql = "SELECT weekday_enabled,weekday_hour,weekday_minute,"
                             "weekend_enabled,weekend_hour,weekend_minute,snooze_min,max_count "
                             "FROM alarm_settings WHERE id=1;";
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK)
        return database_error(data);

    nk_alarm_settings loaded = nk_alarm_settings_default();
    nk_result result = NK_OK;
    int step = sqlite3_step(statement);
    if (step == SQLITE_ROW) {
        int values[8];
        for (int i = 0; i < 8; ++i) {
            if (!read_int(statement, i, &values[i])) {
                result = report(data, NK_ERROR_FORMAT, "Invalid alarm setting type");
                break;
            }
        }
        if (result == NK_OK) {
            loaded.weekday = (nk_alarm_day_setting){values[0] != 0, values[1], values[2]};
            loaded.weekend = (nk_alarm_day_setting){values[3] != 0, values[4], values[5]};
            loaded.snooze_min = values[6];
            loaded.max_count = values[7];
            if ((values[0] != 0 && values[0] != 1) || (values[3] != 0 && values[3] != 1) ||
                !nk_alarm_settings_valid(&loaded))
                result = report(data, NK_ERROR_FORMAT, "Alarm settings are out of range");
        }
    } else if (step != SQLITE_DONE)
        result = database_error(data);

    result = finish(data, statement, result);
    if (result == NK_OK)
        *out_settings = loaded;
    return result;
}

/* 全項目を1回で保存し、成功前には呼び出し元の設定を変更しない。 */
nk_result nk_data_alarm_settings_save(nk_data *data, const nk_alarm_settings *settings) {
    if (data == NULL || data->database == NULL)
        return NK_ERROR_ARGUMENT;
    if (!nk_alarm_settings_valid(settings))
        return report(data, NK_ERROR_ARGUMENT, "Invalid alarm settings");
    if (!sqlite3_get_autocommit(data->database))
        return report(data, NK_ERROR_ARGUMENT, "Alarm settings require autocommit");

    static const char *sql =
        "INSERT INTO alarm_settings(id,weekday_enabled,weekday_hour,weekday_minute,"
        "weekend_enabled,weekend_hour,weekend_minute,snooze_min,max_count) "
        "VALUES(1,?1,?2,?3,?4,?5,?6,?7,?8) "
        "ON CONFLICT(id) DO UPDATE SET weekday_enabled=excluded.weekday_enabled,"
        "weekday_hour=excluded.weekday_hour,weekday_minute=excluded.weekday_minute,"
        "weekend_enabled=excluded.weekend_enabled,weekend_hour=excluded.weekend_hour,"
        "weekend_minute=excluded.weekend_minute,snooze_min=excluded.snooze_min,"
        "max_count=excluded.max_count;";
    const int values[] = {settings->weekday.enabled ? 1 : 0,
                          settings->weekday.hour,
                          settings->weekday.minute,
                          settings->weekend.enabled ? 1 : 0,
                          settings->weekend.hour,
                          settings->weekend.minute,
                          settings->snooze_min,
                          settings->max_count};
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL) != SQLITE_OK)
        return database_error(data);
    nk_result result = NK_OK;
    for (int i = 0; i < 8; ++i) {
        if (sqlite3_bind_int(statement, i + 1, values[i]) != SQLITE_OK) {
            result = database_error(data);
            break;
        }
    }
    if (result == NK_OK && sqlite3_step(statement) != SQLITE_DONE)
        result = database_error(data);
    return finish(data, statement, result);
}
