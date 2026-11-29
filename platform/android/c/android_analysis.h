#ifndef NK_ANDROID_ANALYSIS_H
#define NK_ANDROID_ANALYSIS_H

#include "analysis_job.h"

#include <stdbool.h>

typedef struct nk_android_analysis nk_android_analysis;

/*
 * すべての公開関数をSDLメインスレッドから直列に呼ぶ。
 * createはDBを開かず、パスとsession_idを所有するジョブを作る。*out_workerは事前にNULL。
 */
nk_result nk_android_analysis_create(const char *path, int64_t session_id,
                                     nk_android_analysis **out_worker);

/* 全件を一つのトランザクションで再分析するワーカー。作成時はDBを開かない。 */
nk_result nk_android_analysis_create_reanalysis(const char *path, nk_android_analysis **out_worker);

/*
 * 別スレッドで実行してすぐ戻る。成功はスレッド開始成功で、分析結果はpoll/waitで確認する。
 * 鍵は32バイト。requestとその配列・音源名も開始前にコピーするため、入力は戻った後に解放可能。
 * コピーした鍵は処理終了時、設定は処理終了後に破棄する。呼び出し元の鍵の消去は呼び出し元が行う。
 * IDLEまたはFAILEDから開始できる。前回開始分はwaitで回収してから再試行する。
 * 未回収のスレッドがある場合はALREADY_RUNNING、成功済みの再実行・不正引数はARGUMENT。
 * スレッド開始失敗はIO、確保失敗はMEMORY。開始失敗時は再試行可能。
 */
nk_result nk_android_analysis_start(nk_android_analysis *worker, const void *key, size_t key_size,
                                    const nk_app_job_request *request);

/* 待たずに状態をコピーする。finishedは鍵の消去と処理の後片付けも完了したときだけtrue。 */
nk_result nk_android_analysis_poll(nk_android_analysis *worker, nk_app_job_status *out_status,
                                   bool *out_finished);

/* 終了を待ってスレッドを回収し、処理結果を返す。未開始はNOT_RUNNING。画面の毎フレームから呼ばない。
 */
nk_result nk_android_analysis_wait(nk_android_analysis *worker);

/* 成功結果を借用する。処理中はALREADY_RUNNING、成功前はARGUMENT。destroyまで有効。 */
nk_result nk_android_analysis_results(nk_android_analysis *worker,
                                      const nk_app_night_analysis **out_analysis,
                                      const nk_app_generated_feedback **out_feedback);

/*
 * 実行中なら終了を待つため、アプリ終了時に使う。処理の途中キャンセルは行わない。
 * DB終了失敗時は所有権を保持する。解放成功時だけ*workerをNULLにする。NULLの解放は成功。
 */
nk_result nk_android_analysis_destroy(nk_android_analysis **worker);

#endif
