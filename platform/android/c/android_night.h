#ifndef NK_ANDROID_NIGHT_H
#define NK_ANDROID_NIGHT_H

#include "data.h"

#include <SDL3/SDL.h>

/*
 * SDLのメインスレッドから直列に呼ぶ。
 * この段階では夜間サービスだけを操作する。
 */
void nk_android_night_ui_init(void);

/* SDL初期化・DB準備の成功後、計測スレッド開始前に一度だけ呼ぶ。 */
nk_result nk_android_night_ui_analysis_init(void);

/* メインループから呼ぶ。終了通知の処理と分析状態の更新を行う。 */
nk_result nk_android_night_ui_update(void);

nk_result nk_android_night_ui_event(nk_data *data, SDL_Renderer *renderer, const SDL_Event *event);

nk_result nk_android_night_ui_draw(SDL_Renderer *renderer);

/* UI-thread notification to invalidate cached history after successful deletion. */
bool nk_android_night_ui_take_records_deleted(void);
nk_result nk_android_night_ui_shutdown(void);

#endif
