#ifndef NK_APP_ANALYSIS_JOB_H
#define NK_APP_ANALYSIS_JOB_H

#include "feedback_generate.h"
#include "night_analysis.h"

typedef struct nk_app_analysis_job nk_app_analysis_job;

typedef enum nk_app_job_state {
    NK_APP_JOB_IDLE = 0,
    NK_APP_JOB_RUNNING,
    NK_APP_JOB_SUCCEEDED,
    NK_APP_JOB_FAILED
} nk_app_job_state;

typedef enum nk_app_job_phase {
    NK_APP_JOB_NONE = 0,
    NK_APP_JOB_OPEN,
    NK_APP_JOB_ANALYZE,
    NK_APP_JOB_FEEDBACK,
    NK_APP_JOB_COMMIT,
    NK_APP_JOB_ROLLBACK,
    NK_APP_JOB_CLOSE
} nk_app_job_phase;

typedef struct nk_app_job_status {
    nk_app_job_state state;
    nk_app_job_phase phase;
    nk_result result;
    int64_t session_id;
    uint64_t attempt;
} nk_app_job_status;

typedef struct nk_app_job_request {
    nk_app_analysis_options analysis;
    nk_app_feedback_request feedback;
} nk_app_job_request;

/* 呼び出し中だけ借用する状態コピー。同じワーカースレッドで呼ぶ。UI操作は行わない。 */
typedef void (*nk_app_job_progress)(const nk_app_job_status *status, void *userdata);

/* パスをコピーして所有する。*out_jobは事前にNULL。作成時にはDBを開かない。 */
nk_result nk_app_analysis_job_create(const char *path, int64_t session_id,
                                     nk_app_analysis_job **out_job);

/*
 * IDLEまたはFAILEDから同期実行する。スレッド作成はプラットフォーム側が担当する。
 * 実行スレッド専用のDB接続を開き、分析・フィードバックをまとめて確定してから閉じる。
 * 鍵・requestとその参照先は呼び出し中だけ借用し、保持しない。鍵をログへ出さない。
 * feedback.generated_msはanalysis.computed_ms以降にする。再試行時も最新時刻を渡す。
 * 処理失敗時は両方の保存を戻す。計測品質がFAILEDでも処理・保存成功ならSUCCEEDED。
 * DB終了失敗時は接続を保持してFAILED。次のrunまたはdestroyで閉じ直す。
 * 実行中の再入はALREADY_RUNNING、成功済みの再実行・不正引数はARGUMENT。
 * このオブジェクト自体はスレッド間で共有しない。状態通知は呼び出し側が同期してUIへ渡す。
 */
nk_result nk_app_analysis_job_run(nk_app_analysis_job *job, const void *key, size_t key_size,
                                  const nk_app_job_request *request, nk_app_job_progress progress,
                                  void *userdata);

/* 同じ実行スレッド、または実行終了を待ってから読む。通知内での読み取りも可能。 */
nk_result nk_app_analysis_job_status_get(const nk_app_analysis_job *job,
                                         nk_app_job_status *out_status);

/* 成功時の結果を借用する。destroyまで有効。成功前はARGUMENTで出力を変更しない。 */
nk_result nk_app_analysis_job_results(const nk_app_analysis_job *job,
                                      const nk_app_night_analysis **out_analysis,
                                      const nk_app_generated_feedback **out_feedback);

/* 実行中・通知内はALREADY_RUNNING。終了失敗時は所有権を保持し、成功時だけ*jobをNULLにする。 */
nk_result nk_app_analysis_job_destroy(nk_app_analysis_job **job);

#endif
