#ifndef NK_DATA_MEASUREMENT_H
#define NK_DATA_MEASUREMENT_H

#include "data.h"

#define NK_DATA_MEASUREMENT_MAX_EPOCHS      1680
#define NK_DATA_MEASUREMENT_MAX_EVENTS      65536
#define NK_DATA_MEASUREMENT_REASON_CAPACITY 1024

typedef struct nk_data_measurement {
    int64_t session_id;
    int64_t start_ms;
    int64_t end_ms;
    int tz_min;
    int target_sleep_min;
    int has_alarm_ms;
    int64_t alarm_ms;
    int mic_used;
    int light_used;
    nk_session_end_reason end_reason;
    char placement[64];
    char night_date[11];
    char app_ver[64];
    char algo_ver[64];
    nk_epoch_record *epochs;
    size_t epoch_count;
    nk_event_record *events;
    size_t event_count;
} nk_data_measurement;

/*
 * 終了済みセッションを、epoch・eventと同じDBスナップショットから読み込む。
 * *out_measurementは事前にNULLにする。成功時だけ所有権を呼び出し側へ渡す。
 * 出力と、その配列・文字列は読み取り専用として扱い、free関数で一括解放する。
 * DB接続を閉じた後も出力を利用できる。接続を所有するスレッドから呼ぶ。
 * 30秒単位のepochを0から連続させ、保存行がない区間は取得率0・欠損値で補う。
 * 最終端数を含め最大14時間。eventは時刻、同時刻ならDBのidの順で返す。
 * eventが0件でも、イベント取得機能が接続済みだとは判断しない。
 * night_date・placementのSQL NULLは空文字、event.reasonのNULLはNULLで保持する。
 * 未終了はNK_ERROR_ALREADY_RUNNING、不正引数・存在しないIDはNK_ERROR_ARGUMENT。
 * 不正な記録・容量超過はNK_ERROR_FORMAT、確保失敗はNK_ERROR_MEMORY。
 * DB失敗はNK_ERROR_DATABASE。エラー時は出力を変更しない。
 * 呼び出し側のトランザクションを終了させない。DBへの書き込みは行わない。
 */
nk_result nk_data_measurement_load(nk_data *data, int64_t session_id,
                                   nk_data_measurement **out_measurement);

/* loadで得た出力を配列・event.reasonとともに解放する。NULLは何もしない。 */
void nk_data_measurement_free(nk_data_measurement *measurement);

#endif
