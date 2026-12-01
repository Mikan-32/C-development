#ifndef NK_ANALYSIS_METRICS_H
#define NK_ANALYSIS_METRICS_H

#include "stage.h"

typedef struct nk_analysis_metrics {
    double valid_min;
    double tib_min;
    double unknown_min;
    nk_optional_double tst_min;
    nk_optional_double sol_min;
    nk_optional_double waso_min;
    nk_optional_double se;
    nk_optional_double deep_min;
    nk_optional_double light_min;
    nk_optional_double wake_min;
    nk_optional_int awakenings;
    nk_optional_int turns;
    int has_sleep_interval;
    int64_t onset_ms;
    int64_t final_wake_ms;
} nk_analysis_metrics;

/*
 * 同じinputから作った段階推定結果を集計する。
 * valid_minは有効な加速度の時間、tib_minは段階が不明でない時間。
 * 時間の指標は分、seは0〜1（参照実装に合わせ小数4桁）。
 * optionalのhas_value=0は未算出で、0分とは区別する。
 * has_sleep_interval=1の場合だけonset_ms/final_wake_msを使用できる。
 * 入力は借用し、保持・変更・解放しない。出力は呼び出し側が所有する。
 * NULL引数はNK_ERROR_ARGUMENT、不整合な入力はNK_ERROR_FORMAT。
 * エラー時はout_metricsを変更しない。動的確保・解放は不要。
 */
nk_result nk_analysis_calculate_metrics(const nk_analysis_quality_input *input,
                                        const nk_analysis_stage_result *stages,
                                        nk_analysis_metrics *out_metrics);

#endif
