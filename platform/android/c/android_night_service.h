#ifndef NK_ANDROID_NIGHT_SERVICE_H
#define NK_ANDROID_NIGHT_SERVICE_H

#include "result.h"

#include <stdbool.h>
#include <stdint.h>

// JNIで開始・停止するだけの内部関数。利用状態の判断は管理側に任せる。
nk_result nk_android_bridge_night_start_raw(unsigned int flags, const char *title,
                                            const char *body);
nk_result nk_android_bridge_night_stop_raw(void);

// 再生側だけの利用を開始・終了する。計測側の利用は残す。
nk_result nk_android_bridge_playback_start(void);
nk_result nk_android_bridge_playback_stop(void);

// JNIスレッドからは要求だけを記録し、音声やLVGLは操作しない。
void nk_android_bridge_request_playback_stop(void);
bool nk_android_bridge_take_playback_stop(void);

// サービスの通知を受け取る。停止・失敗後には音声の停止も要求する。
void nk_android_bridge_night_observe(int state);

// 利用終了時に失敗したサービス更新を再試行する。
// SDLメインスレッドで呼ぶ。now_msにはSDL_GetTicks()を渡す。
nk_result nk_android_bridge_night_update(uint64_t now_ms);

// 実際に出力している音の有無を、計測スレッドへ渡す。
void nk_android_bridge_set_sound_audible(bool audible);
bool nk_android_bridge_sound_audible(void);

#ifdef NK_ANDROID_NIGHT_SERVICE_TESTING
// ほかの操作が動いていないテストの開始時だけ呼ぶ。
void nk_android_night_service_reset_for_test(void);
#endif

#endif
