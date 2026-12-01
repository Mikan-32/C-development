#ifndef NK_ANALYSIS_STAGE_H
#define NK_ANALYSIS_STAGE_H

#include "quality.h"

#define NK_ANALYSIS_STAGE_CAPACITY 1680

typedef enum nk_sleep_stage {
    NK_STAGE_UNKNOWN = 0,
    NK_STAGE_WAKE = 1,
    NK_STAGE_LIGHT = 2,
    NK_STAGE_DEEP = 3
} nk_sleep_stage;

typedef struct nk_analysis_stage_config {
    double wake_threshold;
    size_t onset_epochs;
    size_t deep_half_window;
    size_t deep_min_run;
} nk_analysis_stage_config;

typedef struct nk_analysis_stage_result {
    nk_analysis_quality_result quality;
    size_t stage_count;
    int onset_idx;
    int final_sleep_idx;
    uint8_t stages[NK_ANALYSIS_STAGE_CAPACITY];
} nk_analysis_stage_result;

nk_analysis_stage_config nk_analysis_stage_default_config(void);

/*
 * AI-3の段階を推定する。inputの配列・時刻の条件はquality.hと同じ。
 * configがNULLなら既定値を使う。入力と設定は借用し、保持・変更しない。
 * out_resultとその配列は呼び出し側が所有する。動的確保・解放は不要。
 * 引数・設定が不正ならNK_ERROR_ARGUMENT、入力値が不正ならNK_ERROR_FORMAT。
 * エラー時はout_resultを変更しない。
 * 品質がFAILEDならstage_count=0。寝つきがなければ両idxは-1。
 * final_sleep_idxは最後の睡眠エポックの番号（終端を含む）。
 * 深い・浅いを画面に出す条件と確からしさは、別途AI-6に従って判断する。
 */
nk_result nk_analysis_estimate_stages(const nk_analysis_quality_input *input,
                                      const nk_analysis_stage_config *config,
                                      nk_analysis_stage_result *out_result);

#endif
