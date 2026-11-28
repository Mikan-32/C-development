#ifndef NK_DATA_ONSET_HISTORY_H
#define NK_DATA_ONSET_HISTORY_H

#include "data.h"

#define NK_DATA_ONSET_HISTORY_DAYS 7

typedef struct nk_data_onset_day {
    int64_t session_id;
    char quality[13];
    nk_optional_double onset_clock_min;
} nk_data_onset_day;

/*
 * session_idの起床日より前の7日を読む。添字0が前日、6が7日前。
 * 起床日が未保存なら、終了時刻と記録時のtz_minから求める。
 * 同じ日は終了時刻が最新の終了済み計測を採用し、同時刻なら大きいidを選ぶ。
 * 対象セッションより後に終了した計測は含めない。
 * 採用した計測の分析版がalgo_verと一致する場合だけ分析結果を返す。
 * 未記録はsession_id=0。未分析・版違いはqualityが空文字で時刻なし。
 * 寝つき不明はhas_value=0。既知の0時はhas_value=1,value=0で区別する。
 * 寝つき時刻は、その計測のtz_minで0時からの分へ変換する。
 * 入力文字列はNUL終端。呼び出し中だけ借用し、保持しない。
 * 成功時だけ7要素の出力配列を更新する。出力の解放は不要。
 * 接続を所有するスレッドから呼ぶ。DBと呼び出し側のトランザクションを変更しない。
 * 不正引数・存在しないIDはARGUMENT、未終了はALREADY_RUNNING。
 * 不正な保存内容はFORMAT、DB失敗はDATABASE。
 */
nk_result nk_data_onset_history_get(nk_data *data, int64_t session_id, const char *algo_ver,
                                    nk_data_onset_day out_days[NK_DATA_ONSET_HISTORY_DAYS]);

#endif
