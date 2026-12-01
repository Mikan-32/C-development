#ifndef NK_DATA_REANALYSIS_H
#define NK_DATA_REANALYSIS_H

#include "data_night_result.h"

#define NK_DATA_REANALYSIS_DAYS 90

typedef enum nk_data_reanalysis_cause {
    NK_DATA_REANALYSIS_MISSING = 0,
    NK_DATA_REANALYSIS_VERSION,
    NK_DATA_REANALYSIS_HISTORY
} nk_data_reanalysis_cause;

typedef struct nk_data_reanalysis_item {
    int64_t session_id;
    int64_t end_ms;
    nk_data_reanalysis_cause cause;
    int has_previous;
    int64_t previous_computed_ms;
    unsigned int previous_reasons;
} nk_data_reanalysis_item;

typedef struct nk_data_reanalysis_plan {
    int64_t from_ms;
    int64_t now_ms;
    char algo_ver[NK_NIGHT_ALGO_CAPACITY];
    size_t count;
    nk_data_reanalysis_item *items;
} nk_data_reanalysis_plan;

/*
 * 終了時刻が[now_ms-90日,now_ms]にある終了済み計測から再計算一覧を作る。
 * 1日は24時間。UTCミリ秒で両端を含め、下限が負なら0にする。未終了・未来は含めない。
 * 比較する版はnight_result.algo_ver。取得時のsession.algo_verは変更も比較もしない。
 * 最初の未計算・版違いから後の計測をすべて返す。同じ版でも履歴更新の影響を再計算する。
 * 同じ版のFAILED・INSUFFICIENTも計算済みとして扱う。品質と処理エラーは区別する。
 * 終了時刻、同時刻ならIDの昇順。1日複数件も保持し、90件で切り捨てない。
 * previous_reasonsは保存済みの理由。再実行時に使う事実と、再判定するエラーは実行側が選ぶ。
 * これは計画時点の一覧。実行前の削除・変更への対応は実行側で行う。
 * 接続を所有するスレッドから呼ぶ。単一SELECTのスナップショットを使う。
 * エポックの読み込み・再計算・DB更新・トランザクションの開始終了は行わない。
 * *out_planは事前にNULL。成功時だけ所有権を返し、エラー時は出力を変更しない。
 * 出力は読み取り専用。DBを閉じた後も使え、free関数で一括解放する。
 * 対象なしも成功し、count=0・items=NULL。NULL/負時刻/空・長すぎる版はARGUMENT。
 * 対象メタデータの不正はFORMAT、確保失敗はMEMORY、DB失敗はDATABASE。
 */
nk_result nk_data_reanalysis_plan_load(nk_data *data, int64_t now_ms, const char *algo_ver,
                                       nk_data_reanalysis_plan **out_plan);

void nk_data_reanalysis_plan_free(nk_data_reanalysis_plan *plan);

#endif
