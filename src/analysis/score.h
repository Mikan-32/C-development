#ifndef NK_ANALYSIS_SCORE_H
#define NK_ANALYSIS_SCORE_H

#include "metrics.h"

#define NK_SCORE_HISTORY_DAYS 7

typedef enum nk_analysis_score_part {
    NK_SCORE_PART_DURATION = 0,
    NK_SCORE_PART_LATENCY,
    NK_SCORE_PART_CONTINUITY,
    NK_SCORE_PART_EFFICIENCY,
    NK_SCORE_PART_REGULARITY,
    NK_SCORE_PART_COUNT
} nk_analysis_score_part;

typedef enum nk_analysis_score_label {
    NK_SCORE_LABEL_NONE = 0,
    NK_SCORE_LABEL_VERY_GOOD,
    NK_SCORE_LABEL_GOOD,
    NK_SCORE_LABEL_FAIR,
    NK_SCORE_LABEL_RECOVERY,
    NK_SCORE_LABEL_REFERENCE
} nk_analysis_score_label;

typedef struct nk_analysis_score_history_night {
    nk_analysis_quality quality;
    nk_optional_double onset_clock_min;
} nk_analysis_score_history_night;

typedef struct nk_analysis_score_context {
    int target_sleep_min;
    nk_optional_double onset_clock_min;
    nk_analysis_score_history_night history[NK_SCORE_HISTORY_DAYS];
} nk_analysis_score_context;

typedef struct nk_analysis_score_result {
    nk_optional_int score;
    nk_optional_double parts[NK_SCORE_PART_COUNT];
    int usable_weight;
    int reference_only;
    nk_analysis_score_label label;
    /* 強調する項目（AI-4の3章）。has_focus=0なら強調しない。 */
    int has_focus;
    nk_analysis_score_part focus;
} nk_analysis_score_result;

nk_analysis_score_context nk_analysis_score_default_context(void);

/*
 * AI-4のスコアと内訳を計算する。contextがNULLなら既定の目標420分・履歴なし。
 * 目標は360〜540分。時刻は0時からの分で、日付をまたいだ値も正規化する。
 * history[0]は前日、history[6]は7日前。各日1件を渡す。
 * 未記録・寝つき不明はonset_clock_min.has_value=0にする。
 * 規則性は品質OKかつ寝つき時刻ありの夜が3夜以上のときだけ使う。
 * score.has_value=0なら非表示。partsも未設定で、0点とは区別する。
 * partsは項目別の点数（小数2桁）。usable_weightは利用できた配点の合計。
 * focusは達成率（点数÷配点）が最も低い項目。同じなら配点の大きい順
 * （睡眠時間→連続性→寝つき→効率→規則性）で先の項目。すべて0.9以上かスコアなしならhas_focus=0。
 * 入力は借用し、保持・変更・解放しない。出力は呼び出し側が所有する。
 * 不正な引数・設定はNK_ERROR_ARGUMENT、不正な指標はNK_ERROR_FORMAT。
 * エラー時はout_resultを変更しない。動的確保・解放は不要。
 */
nk_result nk_analysis_calculate_score(const nk_analysis_quality_result *quality,
                                      const nk_analysis_metrics *metrics,
                                      const nk_analysis_score_context *context,
                                      nk_analysis_score_result *out_result);

#endif
