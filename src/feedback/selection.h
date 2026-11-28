#ifndef NK_FEEDBACK_SELECTION_H
#define NK_FEEDBACK_SELECTION_H

#include "rules.h"

#define NK_FB_LIST_CAPACITY 4

typedef struct nk_feedback_rule_history {
    nk_optional_int shown_days_ago;
    nk_optional_int closed_days_ago;
    nk_optional_int applied_days_ago;
} nk_feedback_rule_history;

typedef struct nk_feedback_selection_context {
    int recorded_nights;
    nk_feedback_rule_history history[NK_FB_RULE_COUNT + 1];
    int evidence_changed[NK_FB_RULE_COUNT + 1];
} nk_feedback_selection_context;

typedef struct nk_feedback_choice {
    nk_feedback_rule rule;
    nk_feedback_variant variant;
    int is_fallback;
} nk_feedback_choice;

typedef struct nk_feedback_selection {
    nk_feedback_choice home;
    nk_feedback_choice list[NK_FB_LIST_CAPACITY];
    size_t list_count;
    int nights_until_advice;
} nk_feedback_selection;

/*
 * 判定結果からホーム1件・一覧最大4件を選ぶ。NONEは選択なし。
 * recorded_nightsは記録のある日数。同日を重複させず、未記録日は数えない。
 * historyは規則番号で参照する。日数は評価日からの暦日差（0は今日）。
 * 履歴不明はhas_value=0。evidence_changedは根拠の有意な変化を確認したときだけ1。
 * 未判定なら0。例：FB-01の時刻の幅が前回から30分以上変化した場合。
 * 根拠の変化でも、閉じた後7日・反映後14日・FB-12の30日は短縮しない。
 * 同点は規則番号順。一覧にFB-11を確保し、FB-12は最後に置く。
 * ホーム候補なし・記録3夜以上なら、待機期間を満たすFB-09を代替にする。
 * is_fallback=1は一般的な案内で、記録に基づく数値や未接続の断定を足さない。
 * 全候補が待機中なら空の結果。記録3夜未満ならnights_until_adviceに残り夜数。
 * 入力は借用し、変更・保持しない。出力は呼び出し側が所有する。
 * 不正な引数・履歴はNK_ERROR_ARGUMENT、不整合な判定結果はNK_ERROR_FORMAT。
 * エラー時はout_selectionを変更しない。表示履歴の更新・設定変更は行わない。
 */
nk_result nk_feedback_select(const nk_feedback_rule_result *candidates,
                             const nk_feedback_selection_context *context,
                             nk_feedback_selection *out_selection);

#endif
