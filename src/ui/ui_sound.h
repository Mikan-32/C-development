#ifndef NK_UI_SOUND_H
#define NK_UI_SOUND_H

#include "lvgl.h"

// 入眠サウンドの選択・再生・音量・タイマーを操作するカードを作る。
// 画面を消しても再生は続く。操作はすべてSDLメインスレッドから行う。
void nk_ui_sound_build_card(lv_obj_t *parent);

// 更新用タイマーと音声デバイスを解放する。UIやSDLを終了する前に呼ぶ。
// 音源・音量・タイマーの選択値はメモリーに残す。何度呼んでもよい。
void nk_ui_sound_shutdown(void);

#endif
