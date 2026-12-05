#ifndef NK_UI_ALARM_H
#define NK_UI_ALARM_H

#include "alarm_settings.h"
#include "lvgl.h"

/* アプリ起動時に設定を初期値へ戻す。画面の再表示だけでは呼ばない。 */
void nk_ui_alarm_reset_settings(void);

/* 現在の設定をコピーして返す。返り値を編集しても元の設定は変わらない。 */
nk_alarm_settings nk_ui_alarm_get_settings(void);

/* 範囲が正しい場合だけ設定を反映する。失敗時は現在の設定を変えない。 */
bool nk_ui_alarm_set_settings(const nk_alarm_settings *settings);

/* 睡眠モードに、現在の設定の要約と変更ボタンを作る。 */
void nk_ui_alarm_build_card(lv_obj_t *parent);

#endif
