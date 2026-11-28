#ifndef NK_ANALYSIS_AUDIO_METRICS_H
#define NK_ANALYSIS_AUDIO_METRICS_H

#include "stage.h"

typedef struct nk_analysis_audio_metrics {
    nk_optional_double snore_min;
    nk_optional_double breath_bpm;
} nk_analysis_audio_metrics;

/*
 * 保存済みの特徴量から、いびきの合計分数と呼吸数の中央値を集計する。
 * 同じinputから作ったstagesを渡す。録音・マイク取得は行わない。
 * 表示条件はconfidenceと共通。条件未達・FAILED・寝つき不明は未算出。
 * いびきはmic_cov>=0.8の区間だけを合計し、NULLの秒数は加算しない。
 * 呼吸はLIGHT/DEEPかつbreath_q>=0.6で、値のあるエポックだけを使う。
 * 結果は小数1桁。has_value=0は未算出で、計測した0分と区別する。
 * 入力は借用し、保持・変更・解放しない。出力は呼び出し側が所有する。
 * NULL引数はNK_ERROR_ARGUMENT、不正な入力はNK_ERROR_FORMAT。
 * エラー時はout_metricsを変更しない。動的確保・解放は不要。
 */
nk_result nk_analysis_calculate_audio_metrics(const nk_analysis_quality_input *input,
                                              const nk_analysis_stage_result *stages,
                                              nk_analysis_audio_metrics *out_metrics);

#endif
