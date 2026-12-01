#ifndef NK_APP_NIGHT_ANALYSIS_H
#define NK_APP_NIGHT_ANALYSIS_H

#include "audio_metrics.h"
#include "confidence.h"
#include "score.h"

#define NK_APP_ALGO_VER "0.1.0"

typedef struct nk_app_analysis_options {
    int64_t computed_ms;
    int acc_start_failed;
    int analysis_error;
} nk_app_analysis_options;

typedef struct nk_app_night_analysis {
    /* 表示用の計測ID・生成時刻・計測時のUTCとの差・起床日。 */
    int64_t session_id;
    int64_t computed_ms;
    int tz_min;
    char night_date[11];

    nk_analysis_stage_result stages;
    /* 日の表示の帯（AI-3の7.1）。stagesと計測時の現地時刻から作り、DBには保存しない。 */
    nk_analysis_stage_blocks stage_blocks;
    nk_analysis_metrics metrics;
    nk_analysis_audio_metrics audio;
    nk_analysis_score_result score;
    nk_analysis_confidence_result visibility;
} nk_app_night_analysis;

/*
 * 終了済み計測を読み、品質・段階・指標・スコアを計算してnight_resultに保存する。
 * 呼び出し側は、接続を所有するスレッドで保存完了後に呼ぶ。同期処理のためUIから直接呼ばない。
 * optionsは必須。computed_msは呼び出し側が渡すUTCミリ秒で、計測終了以降にする。
 * 失敗フラグは信頼できる情報がある場合だけ1。end_reason=ERRORからは推測しない。
 * 起床日より前の7日分をDBから読み、同じ分析版の履歴で規則性を計算する。
 * 目標時間は計測時のtarget_sleep_min（360〜540）、設置OKはplacement="OK"から読む。
 * 入力は呼び出し中だけ借用する。出力は呼び出し側が所有し、解放は不要。
 * 成功時だけout_resultを更新する。品質がFAILEDでも、判定・保存成功ならNK_OK。
 * 出力のvisibilityと各has_valueに従って画面を表示する。
 * 途中の失敗では結果を保存しない。既存のmoodは保存APIが保持する。
 * 不正引数・古い生成時刻はARGUMENT、未終了はALREADY_RUNNING、不正記録はFORMAT。
 * メモリ確保失敗はMEMORY、DB失敗はDATABASE。呼び出し側のトランザクションは終了しない。
 */
nk_result nk_app_analyze_night(nk_data *data, int64_t session_id,
                               const nk_app_analysis_options *options,
                               nk_app_night_analysis *out_result);

#endif
