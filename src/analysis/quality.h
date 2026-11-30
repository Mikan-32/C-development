#ifndef NK_ANALYSIS_QUALITY_H
#define NK_ANALYSIS_QUALITY_H

#include "data.h"

typedef enum nk_analysis_quality {
    NK_ANALYSIS_QUALITY_OK = 0,
    NK_ANALYSIS_QUALITY_INSUFFICIENT,
    NK_ANALYSIS_QUALITY_FAILED
} nk_analysis_quality;

typedef enum nk_analysis_reason {
    NK_ANALYSIS_Q01 = 1U << 1,
    NK_ANALYSIS_Q02 = 1U << 2,
    NK_ANALYSIS_Q03 = 1U << 3,
    NK_ANALYSIS_Q04 = 1U << 4,
    NK_ANALYSIS_Q05 = 1U << 5,
    NK_ANALYSIS_Q06 = 1U << 6,
    NK_ANALYSIS_Q07 = 1U << 7,
    NK_ANALYSIS_Q08 = 1U << 8,
    NK_ANALYSIS_Q09 = 1U << 9,
    NK_ANALYSIS_Q10 = 1U << 10,
    NK_ANALYSIS_Q11 = 1U << 11
} nk_analysis_reason;

typedef struct nk_analysis_quality_input {
    int64_t start_ms;
    int64_t end_ms;
    int mic_used;
    nk_session_end_reason end_reason;
    int acc_start_failed;
    int analysis_error;
    const nk_epoch_record *epochs;
    size_t epoch_count;
} nk_analysis_quality_input;

typedef struct nk_analysis_quality_result {
    nk_analysis_quality quality;
    unsigned int reasons;
    int64_t valid_ms;
} nk_analysis_quality_result;

/*
 * AI-2の夜ごとの品質を判定する。Q10は夜ごとには付けない。
 * epochsはidxが0から連続する配列。欠損区間にもacc_cov=0の行が必要。
 * 配列の長さは計測時間を30秒単位で切り上げた数（最大1680）。
 * 最後の端数エポックの時間はend_msまでで数える。
 * inputとepochsは呼び出し中だけ借用し、保存・変更・解放しない。
 * out_resultは呼び出し側が所有し、エラー時には変更しない。
 * 不正な引数はNK_ERROR_ARGUMENT、不正な配列・取得率はNK_ERROR_FORMAT。
 * 判定がFAILEDでも、判定処理自体が成功した場合はNK_OKを返す。
 */
nk_result nk_analysis_judge_quality(const nk_analysis_quality_input *input,
                                    nk_analysis_quality_result *out_result);

#endif
