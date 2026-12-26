#ifndef NK_UI_ALARM_H
#define NK_UI_ALARM_H

#include "alarm_settings.h"
#include "data.h"
#include "lvgl.h"

/*
 * DBを接続すると設定を保存する。未接続なら画面確認用にメモリーだけで保持する。
 * DBは借りるだけで、ここでは閉じない。所有者はDBを閉じる前に接続を解除する。
 * OSへの予約は呼び出し側で接続する。
 */

/* メモリー上の設定だけ初期値に戻す。保存済み設定は削除しない。 */
void nk_ui_alarm_reset_settings(void);

/* UI初期化後にDBを接続し、保存済み設定を読む。失敗時は接続と設定を変更しない。
 */
nk_result nk_ui_alarm_attach_database(nk_data *data);

/* 借りていたDBの参照を捨てる。DB自体は閉じない。 */
void nk_ui_alarm_detach_database(void);

/* 現在の設定をコピーして返す。返り値を編集しても元の設定は変わらない。 */
nk_alarm_settings nk_ui_alarm_get_settings(void);

/* 範囲を確認し、DB接続中は保存が成功した場合だけ画面上の設定も変更する。 */
bool nk_ui_alarm_set_settings(const nk_alarm_settings *settings);

/* 設定の保存とは別に、OSへの予約結果を表示する。NULLなら表示を消す。 */
void nk_ui_alarm_set_schedule_status(const char *text);

/* 睡眠モードに、現在の設定の要約と変更ボタンを作る。 */
void nk_ui_alarm_build_card(lv_obj_t *parent);

#endif
