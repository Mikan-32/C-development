/* 合成JSONをSQLCipherのメモリDBへ読み、実際のアプリ分析・保存結果をJSONで返す。
 * tests/eval/check_analysis_golden.pyから起動するPC用テスト補助プログラム。
 * 実機のDB・鍵・計測記録にはアクセスしない。ファイルへの保存も行わない。
 */
#include "data_internal.h"
#include "data_night_result.h"
#include "night_analysis.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NK_TEST_INPUT_CAPACITY (2U * 1024U * 1024U)
#define NK_TEST_KEY            "analysis-golden-test-key"

static char *read_input(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    char *text = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length > 0 && (unsigned long)length <= NK_TEST_INPUT_CAPACITY &&
            fseek(file, 0, SEEK_SET) == 0) {
            text = malloc((size_t)length + 1);
            if (text != NULL) {
                if (fread(text, 1, (size_t)length, file) != (size_t)length) {
                    free(text);
                    text = NULL;
                } else {
                    text[length] = '\0';
                    /* JSONの途中のNULで、末尾を見落とさない。 */
                    if (strlen(text) != (size_t)length) {
                        free(text);
                        text = NULL;
                    }
                }
            }
        }
    }
    if (fclose(file) != 0) {
        free(text);
        text = NULL;
    }
    return text;
}

static int insert_json(nk_data *data, const char *sql, const char *text) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        result = sqlite3_bind_text(statement, 1, text, -1, SQLITE_TRANSIENT);
    }
    if (result == SQLITE_OK) {
        result = sqlite3_step(statement) == SQLITE_DONE ? SQLITE_OK : SQLITE_ERROR;
    }
    int closed = sqlite3_finalize(statement);
    return result == SQLITE_OK && closed == SQLITE_OK;
}

static int seed(nk_data *data, const char *text) {
    static const char *session_sql =
        "INSERT INTO session(id,start_ms,end_ms,tz_min,night_date,end_reason,target_sleep_min,"
        "mic_used,light_used,placement,app_ver,algo_ver) SELECT "
        "1,json_extract(?1,'$.session.start_clock_min')*60000,"
        "json_extract(?1,'$.session.start_clock_min')*60000+json_array_length(?1,'$.epochs')*30000,"
        "0,date((json_extract(?1,'$.session.start_clock_min')*60000+"
        "json_array_length(?1,'$.epochs')*30000)/1000,'unixepoch'),"
        "json_extract(?1,'$.session.end_reason'),json_extract(?1,'$.session.target_sleep_min'),"
        "json_extract(?1,'$.session.mic_used'),0,json_extract(?1,'$.session.placement'),"
        "'golden-test',json_extract(?1,'$.algo_ver');";
    static const char *epoch_sql =
        "INSERT INTO epoch(session_id,idx,acc_cov,mic_cov,move_n,move_mg,micro_mg,posture,"
        "snd_db_mean,snd_db_p95,snore_s,breath_bpm,breath_q,lux,flags) SELECT "
        "1,json_extract(value,'$.idx'),json_extract(value,'$.acc_cov'),"
        "json_extract(value,'$.mic_cov'),json_extract(value,'$.move_n'),"
        "json_extract(value,'$.move_mg'),json_extract(value,'$.micro_mg'),"
        "json_extract(value,'$.posture'),json_extract(value,'$.snd_db_mean'),"
        "json_extract(value,'$.snd_db_p95'),json_extract(value,'$.snore_s'),"
        "json_extract(value,'$.breath_bpm'),json_extract(value,'$.breath_q'),"
        "json_extract(value,'$.lux'),json_extract(value,'$.flags') "
        "FROM json_each(?1,'$.epochs');";
    return insert_json(data, session_sql, text) && insert_json(data, epoch_sql, text);
}

static const char *score_label(nk_analysis_score_label label) {
    switch (label) {
    case NK_SCORE_LABEL_NONE:
        return NULL;
    case NK_SCORE_LABEL_VERY_GOOD:
        return "とても良い";
    case NK_SCORE_LABEL_GOOD:
        return "良い";
    case NK_SCORE_LABEL_FAIR:
        return "まずまず";
    case NK_SCORE_LABEL_RECOVERY:
        return "回復を優先";
    case NK_SCORE_LABEL_REFERENCE:
        return "参考値";
    }
    return NULL;
}

static const char *score_focus(const nk_analysis_score_result *score) {
    static const char *names[] = {"duration", "latency", "continuity", "efficiency", "regularity"};
    return score->has_focus ? names[score->focus] : NULL;
}

/* [始まり, 終わり（含まない）, 段階] の並び。最大の区間数でも容量に収まる。 */
static int stage_blocks_json(const nk_analysis_stage_blocks *blocks, char *json, size_t capacity) {
    size_t used = 0;
    json[used++] = '[';
    for (size_t i = 0; i < blocks->count; ++i) {
        const nk_analysis_stage_block *block = &blocks->blocks[i];
        int count = snprintf(json + used, capacity - used, "%s[%d,%d,%d]", i > 0 ? "," : "",
                             block->start_idx, block->end_idx, block->stage);
        if (count < 0 || (size_t)count >= capacity - used) {
            return 0;
        }
        used += (size_t)count;
    }
    if (capacity - used < 2) {
        return 0;
    }
    json[used++] = ']';
    json[used] = '\0';
    return 1;
}

static int write_result(nk_data *data, const nk_app_night_analysis *analysis, int64_t start_ms) {
    nk_data_night_result stored;
    int found = 0;
    if (nk_data_night_result_get(data, 1, &stored, &found) != NK_OK || !found ||
        stored.stage_count != analysis->stages.stage_count ||
        memcmp(stored.hypnogram, analysis->stages.stages, stored.stage_count) != 0 ||
        stored.score.has_value != analysis->score.score.has_value ||
        (stored.score.has_value && stored.score.value != analysis->score.score.value)) {
        return 0;
    }
    int onset_idx = -1;
    int final_idx = -1;
    if (stored.has_sleep_interval) {
        if (stored.onset_ms < start_ms || stored.final_wake_ms <= start_ms) {
            return 0;
        }
        int64_t onset = (stored.onset_ms - start_ms) / 30000;
        int64_t final = (stored.final_wake_ms - start_ms) / 30000 - 1;
        if (onset >= (int64_t)stored.stage_count || final >= (int64_t)stored.stage_count) {
            return 0;
        }
        onset_idx = (int)onset;
        final_idx = (int) final;
    }
    if (onset_idx != analysis->stages.onset_idx || final_idx != analysis->stages.final_sleep_idx) {
        return 0;
    }
    char hypnogram[2 * NK_NIGHT_STAGE_CAPACITY + 3];
    size_t used = 0;
    hypnogram[used++] = '[';
    for (size_t i = 0; i < stored.stage_count; ++i) {
        if (i > 0) {
            hypnogram[used++] = ',';
        }
        hypnogram[used++] = (char)('0' + stored.hypnogram[i]);
    }
    hypnogram[used++] = ']';
    hypnogram[used] = '\0';
    /* 1区間は "[1679,1680,3]," の14文字以内。 */
    char blocks[14 * NK_ANALYSIS_STAGE_BLOCK_CAPACITY + 3];
    if (!stage_blocks_json(&analysis->stage_blocks, blocks, sizeof(blocks))) {
        return 0;
    }
    static const char *sql =
        "WITH reason_names(name,bit) AS (VALUES('Q01',2),('Q02',4),('Q03',8),('Q04',16),"
        "('Q05',32),('Q06',64),('Q07',128),('Q08',256),('Q09',512),('Q10',1024),('Q11',2048)) "
        "SELECT json_object('algo_ver',algo_ver,'quality',quality,'reasons',json((SELECT "
        "json_group_array(name) "
        "FROM reason_names WHERE (night_result.reasons & bit)!=0)),"
        "'confidence',confidence,'stage_confidence',stage_confidence,"
        "'valid_min',valid_min,'tib_min',tib_min,'unknown_min',unknown_min,"
        "'tst_min',tst_min,'sol_min',sol_min,'waso_min',waso_min,'awakenings',awakenings,"
        "'se',se,'deep_min',deep_min,'light_min',light_min,'wake_min',wake_min,'turns',turns,"
        "'snore_min',snore_min,'breath_bpm',breath_bpm,'onset_idx',?2,'final_wake_idx',?3,"
        "'score',score,'score_parts',json(score_parts),'score_reference_only',"
        "json(CASE score_reference_only WHEN 1 THEN 'true' ELSE 'false' END),"
        "'score_label',?4,'hypnogram',json(?1),'stage_blocks',json(?5),'score_focus',?6) "
        "FROM night_result WHERE session_id=1;";
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(data->database, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        result = sqlite3_bind_text(statement, 1, hypnogram, -1, SQLITE_TRANSIENT);
    }
    if (result == SQLITE_OK) {
        result = onset_idx < 0 ? sqlite3_bind_null(statement, 2)
                               : sqlite3_bind_int(statement, 2, onset_idx);
    }
    if (result == SQLITE_OK) {
        result = final_idx < 0 ? sqlite3_bind_null(statement, 3)
                               : sqlite3_bind_int(statement, 3, final_idx);
    }
    if (result == SQLITE_OK) {
        const char *label = score_label(analysis->score.label);
        result = label == NULL ? sqlite3_bind_null(statement, 4)
                               : sqlite3_bind_text(statement, 4, label, -1, SQLITE_STATIC);
    }
    if (result == SQLITE_OK) {
        result = sqlite3_bind_text(statement, 5, blocks, -1, SQLITE_TRANSIENT);
    }
    if (result == SQLITE_OK) {
        const char *focus = score_focus(&analysis->score);
        result = focus == NULL ? sqlite3_bind_null(statement, 6)
                               : sqlite3_bind_text(statement, 6, focus, -1, SQLITE_STATIC);
    }
    if (result == SQLITE_OK) {
        if (sqlite3_step(statement) != SQLITE_ROW) {
            result = SQLITE_ERROR;
        } else {
            const unsigned char *json = sqlite3_column_text(statement, 0);
            result = json != NULL && puts((const char *)json) >= 0 ? SQLITE_OK : SQLITE_ERROR;
        }
    }
    int closed = sqlite3_finalize(statement);
    return result == SQLITE_OK && closed == SQLITE_OK;
}

int main(int argc, char **argv) {
    if (argc != 2) {
        (void)fprintf(stderr, "Usage: nk_analysis_golden_check input.json\n");
        return 2;
    }
    char *text = read_input(argv[1]);
    if (text == NULL) {
        (void)fprintf(stderr, "Cannot read input JSON (maximum 2 MiB).\n");
        return 1;
    }
    nk_data *data = NULL;
    nk_result result = nk_data_open(&data, ":memory:", NK_TEST_KEY, sizeof(NK_TEST_KEY) - 1);
    int success = 0;
    sqlite3_stmt *statement = NULL;
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_data_create_schema(data);
    if (result != NK_OK) {
        goto cleanup;
    }
    if (!seed(data, text)) {
        (void)fprintf(stderr, "Cannot load synthetic session/epochs: %s\n",
                      sqlite3_errmsg(data->database));
        goto cleanup;
    }
    if (sqlite3_prepare_v2(data->database, "SELECT start_ms,end_ms FROM session WHERE id=1;", -1,
                           &statement, NULL) != SQLITE_OK ||
        sqlite3_step(statement) != SQLITE_ROW) {
        goto cleanup;
    }
    int64_t start_ms = sqlite3_column_int64(statement, 0);
    int64_t end_ms = sqlite3_column_int64(statement, 1);
    if (sqlite3_finalize(statement) != SQLITE_OK) {
        statement = NULL;
        goto cleanup;
    }
    statement = NULL;
    if (end_ms < 0 || end_ms == INT64_MAX) {
        goto cleanup;
    }
    nk_app_analysis_options options = {.computed_ms = end_ms + 1};
    nk_app_night_analysis analysis;
    result = nk_app_analyze_night(data, 1, &options, &analysis);
    if (result == NK_OK) {
        success = write_result(data, &analysis, start_ms);
    }
cleanup:
    if (!success) {
        (void)fprintf(stderr, "Golden analysis failed: result=%d%s%s\n", (int)result,
                      data != NULL ? " detail=" : "", data != NULL ? nk_data_last_error(data) : "");
    }
    if (sqlite3_finalize(statement) != SQLITE_OK) {
        success = 0;
    }
    if (data != NULL && nk_data_close(data) != NK_OK) {
        success = 0;
    }
    free(text);
    return success ? 0 : 1;
}
