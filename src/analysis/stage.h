#ifndef NK_ANALYSIS_STAGE_H
#define NK_ANALYSIS_STAGE_H

#include "quality.h"

#define NK_ANALYSIS_STAGE_CAPACITY 1680
/* 日の表示の帯（AI-3の7.1）は、現地時刻の15分ごとに区切る。 */
#define NK_ANALYSIS_STAGE_BLOCK_MINUTES 15
/* 区切りの数は、始まりが区切りの途中でも「エポック数÷30＋2」を超えない。 */
#define NK_ANALYSIS_STAGE_BLOCK_CAPACITY (NK_ANALYSIS_STAGE_CAPACITY / 30 + 2)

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

typedef struct nk_analysis_stage_block {
    int start_idx; /* 始まりのエポック */
    int end_idx;   /* 終わりのエポック（含まない） */
    int stage;     /* nk_sleep_stage。品質INSUFFICIENTの夜の「眠り」はNK_STAGE_LIGHT */
} nk_analysis_stage_block;

typedef struct nk_analysis_stage_blocks {
    size_t count;
    nk_analysis_stage_block blocks[NK_ANALYSIS_STAGE_BLOCK_CAPACITY];
} nk_analysis_stage_blocks;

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

/*
 * 段階の並びを、日の表示の帯（AI-3の7.1）にまとめる。
 * start_msは計測開始のUTCミリ秒、tz_minは計測時のUTCとの差（分）。現地時刻の0・15・30・45分で区切る。
 * 区切りのエポックの半分以上が不明なら不明。それ以外は不明を除いて最も多い段階で、
 * 同じ数なら覚醒→浅い→深いの順に選ぶ。品質INSUFFICIENTの夜は浅い・深いを合わせて「眠り」と数える。
 * 同じ段階の区切りが続けば1つの区間にまとめる。stage_count=0ならcount=0。
 * 入力は借用し、変更しない。出力は呼び出し側が所有し、解放は不要。
 * 引数が不正ならNK_ERROR_ARGUMENT、段階の値が不正ならNK_ERROR_FORMAT。
 * エラー時はout_blocksを変更しない。
 */
nk_result nk_analysis_make_stage_blocks(const nk_analysis_stage_result *stages, int64_t start_ms,
                                        int tz_min, nk_analysis_stage_blocks *out_blocks);

#endif
