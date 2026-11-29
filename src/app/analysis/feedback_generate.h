#ifndef NK_APP_FEEDBACK_GENERATE_H
#define NK_APP_FEEDBACK_GENERATE_H

#include "feedback_inputs.h"

typedef struct nk_app_feedback_request {
    int64_t generated_ms;
    int target_sleep_min;
    const nk_app_feedback_options *observations;
    nk_optional_int curtain_connected;
    nk_optional_int curtain_before_alarm;
    nk_optional_double alarm_clock_min;
    nk_optional_int automode_on;
    int tz_min;
    int evidence_changed[NK_FB_RULE_COUNT + 1];
} nk_app_feedback_request;

typedef struct nk_app_generated_feedback {
    nk_feedback_selection selection;
    nk_feedback_advice home;
    nk_feedback_advice list[NK_FB_LIST_CAPACITY];
} nk_app_generated_feedback;

/*
 * 履歴を読み、判定・選択・文章生成・一括保存する。設定変更と表示履歴の更新は行わない。
 * target_sleep_minは現在の目標360〜540分。未取得の設定はhas_value=0。
 * 操作履歴と記録夜数はDBから読む。tz_minは評価時点のUTCとの差（-840〜840分）。
 * evidence_changedは根拠の変化を確認できた規則だけ1。添字0は0にする。
 * 文面の根拠が足りない候補は選択から外す。一般案内は記録日数が3日以上の場合に使う。
 * 保存JSONのvalues_json.selected=trueが今回の採用行。home・list_indexも同じJSONに保存する。
 * 不採用となった以前の行はselected=falseとなり、本文と操作履歴を保持する。
 * 接続を所有するスレッドから呼ぶ。同期処理のためUIから直接呼ばない。
 * 入力は呼び出し中だけ借用する。*out_feedbackは事前にNULLにする。
 * 成功時だけ所有権を返す。出力は読み取り専用とし、free関数で解放する。
 * 失敗時は出力を変更しない。一括保存の失敗時はDB更新を戻す。
 */
nk_result nk_app_generate_feedback(nk_data *data, int64_t session_id,
                                   const nk_app_feedback_request *request,
                                   nk_app_generated_feedback **out_feedback);

/* generateで得た出力を解放する。NULLは何もしない。 */
void nk_app_generated_feedback_free(nk_app_generated_feedback *feedback);

#endif
