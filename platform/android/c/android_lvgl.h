#ifndef NK_ANDROID_LVGL_H
#define NK_ANDROID_LVGL_H

#include "data.h"

#include <SDL3/SDL.h>
#include <stdbool.h>

#define NK_ANDROID_UI_WIDTH  390
#define NK_ANDROID_UI_HEIGHT 844

typedef struct nk_android_lvgl nk_android_lvgl;

/*
 * SDLとDBの準備後、UIスレッドから直列に呼ぶ。同時に1つだけ作る。
 * rendererとdataは借用する。destroyより先に解放しない。
 * 日本語フォントはSDLのファイルAPIで読む。APK内はfonts/からのパスを渡す。
 */

/* 共有UI・描画先・入力先を作り、保存済みアラーム設定を読み込む。 */
nk_result nk_android_lvgl_create(SDL_Renderer *renderer, nk_data *data, const char *font_path,
                                 nk_android_lvgl **out_ui);

/* 共有UI用の座標系へ戻し、次の描画を要求する。 */
nk_result nk_android_lvgl_activate(nk_android_lvgl *ui);

/* SDLのマウスイベントをタッチの代役として入力する。指イベントとの二重処理はしない。 */
nk_result nk_android_lvgl_event(nk_android_lvgl *ui, const SDL_Event *event);

/* 背景移行・画面切り替え時に、押したままの入力と未処理の入力を捨てる。 */
void nk_android_lvgl_reset_input(nk_android_lvgl *ui);

/* LVGLを更新し、変化があった場合にSDLへ描画する。背景では呼ばない。 */
nk_result nk_android_lvgl_draw(nk_android_lvgl *ui);

/* 計測・結果の確認画面への切り替え要求を1回だけ取り出す。 */
bool nk_android_lvgl_take_check_request(nk_android_lvgl *ui);

/* UIと所有する描画資源を解放する。借りたDBとrendererは解放しない。NULLも可。 */
void nk_android_lvgl_destroy(nk_android_lvgl *ui);

// アラーム処理中は通常予約の更新を止め、解除後に保存済み設定で更新する。
void nk_android_lvgl_pause_alarm_schedule(nk_android_lvgl *ui, bool paused);

#endif
