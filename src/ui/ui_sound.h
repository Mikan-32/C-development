#ifndef NK_UI_SOUND_H
#define NK_UI_SOUND_H

#include "lvgl.h"

#include <stdbool.h>

// 再生前のサービス確保と、再生終了後の解放を接続する。
// 同じSDLメインスレッドから呼ぶ。コールバックからの再入は禁止する。
typedef struct nk_ui_sound_platform_ops {
    bool (*start)(void *userdata);
    void (*stop)(void *userdata);
    void *userdata;
} nk_ui_sound_platform_ops;

// 再生停止中に登録する。NULLなら解除する。
bool nk_ui_sound_set_platform(const nk_ui_sound_platform_ops *ops);

// falseならLVGLを操作せず、音声の期限だけ確認する。
void nk_ui_sound_update(bool refresh_view);

// falseなら画面を操作せずに音声を停止する。
void nk_ui_sound_stop(bool refresh_view);

// update後の状態から、音量とフェードを反映した音の有無を返す。
bool nk_ui_sound_is_audible(void);

// 入眠サウンドの選択・再生・音量・タイマーを操作するカードを作る。
// 画面を消しても再生は続く。操作はすべてSDLメインスレッドから行う。
void nk_ui_sound_build_card(lv_obj_t *parent);

// 更新用タイマーと音声デバイスを解放する。UIやSDLを終了する前に呼ぶ。
// 音源・音量・タイマーの選択値はメモリーに残す。何度呼んでもよい。
void nk_ui_sound_shutdown(void);

#endif
