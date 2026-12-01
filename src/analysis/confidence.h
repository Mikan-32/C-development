#ifndef NK_ANALYSIS_CONFIDENCE_H
#define NK_ANALYSIS_CONFIDENCE_H

#include "metrics.h"

typedef enum nk_analysis_confidence {
    NK_CONFIDENCE_NONE = 0,
    NK_CONFIDENCE_LOW,
    NK_CONFIDENCE_MED,
    NK_CONFIDENCE_HIGH
} nk_analysis_confidence;

typedef struct nk_analysis_confidence_context {
    int placement_ok;
    int usable_score_weight;
} nk_analysis_confidence_context;

typedef struct nk_analysis_confidence_result {
    nk_analysis_confidence confidence;
    nk_analysis_confidence stage_confidence;
    int show_metrics;
    int show_stages;
    int show_stage_breakdown;
    int show_score;
    int score_reference_only;
    int show_snore;
    int show_breath;
} nk_analysis_confidence_result;

/*
 * 同じinputから作った段階推定結果の確からしさと、夜単位の表示条件を返す。
 * placement_okは試し計測がOKのときだけ1。未実施・不明・WARNは0。
 * usable_score_weightはスコア計算で使えた配点（0〜100）。未計算は0。
 * contextがNULLなら、上の2項目はともに0として扱う。
 * NONEは未算出。show_metrics=1でも、各指標のhas_valueの確認が必要。
 * 入力は借用し、保持・変更・解放しない。出力は呼び出し側が所有する。
 * 不正な引数・設定はNK_ERROR_ARGUMENT、不正なデータはNK_ERROR_FORMAT。
 * エラー時はout_resultを変更しない。画面操作・動的確保は行わない。
 */
nk_result nk_analysis_evaluate_confidence(const nk_analysis_quality_input *input,
                                          const nk_analysis_stage_result *stages,
                                          const nk_analysis_confidence_context *context,
                                          nk_analysis_confidence_result *out_result);

#endif
