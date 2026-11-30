#ifndef NK_ANDROID_ANALYSIS_FLOW_H
#define NK_ANDROID_ANALYSIS_FLOW_H

#include "android_analysis.h"

typedef struct nk_android_analysis_flow nk_android_analysis_flow;

/* SDLメインスレッドで呼ぶ。成功時に32バイトの鍵を出力する。userdataはflowの寿命中借用する。 */
typedef nk_result (*nk_android_analysis_key_provider)(void *userdata, unsigned char *key,
                                                      size_t size);

/* パスをコピーする。target_sleep_minは現在の目標360〜540分。*out_flowは事前にNULL。 */
nk_result nk_android_analysis_flow_create(const char *path, int target_sleep_min,
                                          nk_android_analysis_key_provider provider, void *userdata,
                                          nk_android_analysis_flow **out_flow);

/*
 * 起動時の復旧後にSDLメインスレッドから呼ぶ。DB操作せず再分析の開始を予約する。
 * 次のupdateから別スレッドで一覧作成・全件処理を行う。busy中はALREADY_RUNNING。
 * 実行中・失敗して再試行待ちの間は新しい計測を始めないこと。
 * 失敗時はretryで全件をやり直す。対象なしの成功はtotal=0でresultsを持たない。
 * resetによる中止・破棄は、実行中を除いて可能（記録を削除する場合に使う）。
 */
nk_result nk_android_analysis_flow_reanalyze(nk_android_analysis_flow *flow);

/*
 * 保存成功を通知するコールバック。この関数だけ計測スレッドから呼べる。
 * 複数の未処理通知は最後のIDにまとめる。アプリはbusy中の新規計測を拒否する。
 * NULLのuserdata・正でないIDは無視する。解放前に通知元を停止・joinすること。
 */
void nk_android_analysis_flow_notify_saved(int64_t session_id, void *userdata);

/*
 * 以下はSDLメインスレッドから直列に呼ぶ。updateは終了を確認してから次の通知を処理する。
 * now_msは評価時点のUTCミリ秒、tz_minはその時点のUTCとの差（-840〜840分）。
 * 同じIDの再通知では再実行しない。失敗後はretryを明示的に呼ぶ。
 * 鍵は開始ごとにproviderから取得し、startがコピーした直後にローカル分を消去する。
 */
nk_result nk_android_analysis_flow_update(nk_android_analysis_flow *flow, int64_t now_ms,
                                          int tz_min);
nk_result nk_android_analysis_flow_retry(nk_android_analysis_flow *flow, int64_t now_ms,
                                         int tz_min);
bool nk_android_analysis_flow_busy(const nk_android_analysis_flow *flow);
nk_result nk_android_analysis_flow_status(const nk_android_analysis_flow *flow,
                                          nk_app_job_status *out_status);

/* 結果は次のIDの処理開始・reset・destroyまで借用できる。表示履歴は更新しない。 */
nk_result nk_android_analysis_flow_results(nk_android_analysis_flow *flow,
                                           const nk_app_night_analysis **out_analysis,
                                           const nk_app_generated_feedback **out_feedback);

/* busy中はALREADY_RUNNING。記録削除前に結果を解放する。 */
nk_result nk_android_analysis_flow_reset(nk_android_analysis_flow *flow);

/* 通知元を停止・joinした後に呼ぶ。実行中なら終了を待つ。成功時だけ*flowをNULLにする。 */
nk_result nk_android_analysis_flow_destroy(nk_android_analysis_flow **flow);

#endif
