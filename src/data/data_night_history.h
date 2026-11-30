#ifndef NK_DATA_NIGHT_HISTORY_H
#define NK_DATA_NIGHT_HISTORY_H

#include "data_measurement.h"
#include "data_night_result.h"

#define NK_DATA_NIGHT_HISTORY_CAPACITY 14

typedef struct nk_data_history_night {
    char night_date[11];
    int days_ago;
    nk_data_night_result result;
    nk_data_measurement *measurement;
} nk_data_history_night;

typedef struct nk_data_night_history {
    int64_t anchor_session_id;
    char anchor_date[11];
    int recorded_nights;
    size_t night_count;
    nk_data_history_night nights[NK_DATA_NIGHT_HISTORY_CAPACITY];
} nk_data_night_history;

/*
 * 指定した終了済み計測の起床日を基準に、最大14夜の分析結果と計測データを読む。
 * 基準日を含む。新しい日付順で、days_agoは暦日差。未記録日のダミー行は作らない。
 * 14日より古い記録も含める。各規則の日数制限は判定側で適用する。
 * 起床日が未保存なら終了時刻とtz_minから求める。有効な起床日を持つ計測が対象。
 * 基準より後に終了した計測と、同時刻でidが大きい計測は含めない。
 * 同日は終了時刻が最新の1件。同時刻ならidが大きい1件を選ぶ。
 * 選んだ計測にalgo_verと同じ版の分析結果がある夜だけnightsへ格納する。
 * recorded_nightsは、分析版・分析有無によらない記録日数。14夜の上限も適用しない。
 * FAILED・INSUFFICIENTも保持する。取得機能の接続済み・イベントの完全性は推測しない。
 * *out_historyは事前にNULLにする。成功時だけ呼び出し側へ所有権を渡す。
 * 出力全体を読み取り専用として扱い、free関数で一括解放する。DBを閉じた後も利用可能。
 * 接続を所有するスレッドから呼ぶ。同じDBスナップショットから読み、書き込みは行わない。
 * 呼び出し側のトランザクションを終了しない。エラー時は出力を変更しない。
 * 不正引数・存在しないIDはARGUMENT、未終了はALREADY_RUNNING。
 * 不正な対象記録はFORMAT、確保失敗はMEMORY、DB失敗はDATABASE。
 */
nk_result nk_data_night_history_load(nk_data *data, int64_t session_id, const char *algo_ver,
                                     nk_data_night_history **out_history);

/* loadの出力を、全夜の計測データとともに解放する。NULLは何もしない。 */
void nk_data_night_history_free(nk_data_night_history *history);

#endif
