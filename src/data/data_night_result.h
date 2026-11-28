#ifndef NK_DATA_NIGHT_RESULT_H
#define NK_DATA_NIGHT_RESULT_H

#include "data.h"

#define NK_NIGHT_ALGO_CAPACITY  32
#define NK_NIGHT_JSON_CAPACITY  256
#define NK_NIGHT_STAGE_CAPACITY 1680

typedef enum nk_data_night_metric {
    NK_NIGHT_TST = 0,
    NK_NIGHT_SOL,
    NK_NIGHT_WASO,
    NK_NIGHT_SE,
    NK_NIGHT_DEEP,
    NK_NIGHT_LIGHT,
    NK_NIGHT_WAKE,
    NK_NIGHT_SNORE,
    NK_NIGHT_BREATH,
    NK_NIGHT_METRIC_COUNT
} nk_data_night_metric;

typedef struct nk_data_night_result {
    int64_t session_id;
    char algo_ver[NK_NIGHT_ALGO_CAPACITY];
    int64_t computed_ms;
    char quality[13];
    unsigned int reasons;
    char confidence[5];
    char stage_confidence[5];
    double valid_min;
    double tib_min;
    double unknown_min;
    nk_optional_double metrics[NK_NIGHT_METRIC_COUNT];
    nk_optional_int awakenings;
    nk_optional_int turns;
    nk_optional_int score;
    int score_reference_only;
    int has_sleep_interval;
    int64_t onset_ms;
    int64_t final_wake_ms;
    char score_parts[NK_NIGHT_JSON_CAPACITY];
    uint8_t hypnogram[NK_NIGHT_STAGE_CAPACITY];
    size_t stage_count;
    nk_optional_int mood;
} nk_data_night_result;

/*
 * 終了済みセッションの分析結果を保存する。同じsession_idは更新し、既存のmoodは保持する。
 * qualityはOK/INSUFFICIENT/FAILED、confidenceは空文字/HIGH/MED/LOW。
 * stage_confidenceは空文字/MED/LOW。空文字はNULLとして保存する。
 * metricsはSEが0〜1、BREATHが回/分、その他が分。has_value=0はNULL。
 * FAILEDの推定値は未設定、INSUFFICIENTの確からしさはLOWか未設定。
 * scoreなしならscore_partsは空文字、ありならJSONオブジェクトを指定する。
 * stage_count=0はhypnogramをNULLにする。段階の値は0〜3。
 * has_sleep_interval=0は寝つき・最終覚醒時刻をともにNULLにする。
 * computed_msはセッション終了以降。未終了はNK_ERROR_ALREADY_RUNNING。
 * 無効な引数・ID・保存済みより古いcomputed_msはNK_ERROR_ARGUMENT。
 * SQL制約・DB失敗はNK_ERROR_DATABASE。
 * 入力は呼び出し中だけ借用する。文字列・配列を含め保持・変更しない。
 * 接続を所有するスレッドから呼ぶ。呼び出し側のトランザクションを終了させない。
 */
nk_result nk_data_night_result_save(nk_data *data, const nk_data_night_result *record);

/*
 * 成功時だけout_foundを更新する。該当なしは0で、out_recordは変更しない。
 * 見つかればout_found=1で、所有する文字列・配列を含めout_recordへコピーする。
 * 不正な保存内容・容量超過はNK_ERROR_FORMAT、DB失敗はNK_ERROR_DATABASE。
 * エラー時は両出力を変更しない。出力は呼び出し側が所有し、解放は不要。
 */
nk_result nk_data_night_result_get(nk_data *data, int64_t session_id,
                                   nk_data_night_result *out_record, int *out_found);

#endif
