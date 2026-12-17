#ifndef NK_UI_ALARM_RINGING_H
#define NK_UI_ALARM_RINGING_H

#include "alarm.h"
#include "lvgl.h"

#include <stdbool.h>

// 鳴動画面を作るときに渡す表示内容と操作先。
typedef struct nk_ui_alarm_ringing_config {
  const nk_alarm *alarm;
  const char *clock_text;
  bool stop_pending;
  bool stop_failed;
  lv_event_cb_t on_stop;
  void *userdata;
  int snooze_min;
  bool snooze_pending;
  bool snooze_failed;
  lv_event_cb_t on_snooze;
} nk_ui_alarm_ringing_config;

// 作成した画面の部品。メンバーの変更は、このヘッダーの関数に任せる。
typedef struct nk_ui_alarm_ringing_view {
  lv_obj_t *root;
  lv_obj_t *clock;
  lv_obj_t *status;
  lv_obj_t *stop_button;
  bool stop_connected;
  lv_obj_t *snooze_button;
} nk_ui_alarm_ringing_view;

/*
 * すべてUIスレッドから呼ぶ。
 * alarmとclock_textは作成時だけ読み取り、ポインタを保持しない。
 * userdataはボタンの操作で使うため、画面が存在する間は有効にしておく。
 * 親画面を削除した後は、viewに保存した部品を使わない。
 */

// 鳴動中の画面を作る。引数が不正、または鳴動中でなければfalseを返す。
bool nk_ui_alarm_ringing_build(lv_obj_t *parent,
                               const nk_ui_alarm_ringing_config *config,
                               nk_ui_alarm_ringing_view *out_view);

// 表示中の時計を更新する。NULLや空文字の場合は「--:--」を表示する。
void nk_ui_alarm_ringing_set_clock(const nk_ui_alarm_ringing_view *view,
                                   const char *clock_text);

// 停止確認中・停止失敗の表示と、停止ボタンの有効状態を更新する。
void nk_ui_alarm_ringing_set_stop_status(const nk_ui_alarm_ringing_view *view,
                                         bool pending, bool failed);

/*
 * 以下は共通UIの画面切り替えに接続するための関数。
 * nk_ui_init後、UIスレッドから呼ぶ。
 * alarmとuserdataは、resetまたは次のopenまで有効にしておく。
 */

// 鳴動中のアラームを登録し、NT-03を開く。
bool nk_ui_alarm_ringing_open(const nk_alarm *alarm, lv_event_cb_t on_stop,
                              void *userdata);

// 現在の鳴動画面について、停止確認中・失敗の表示を更新する。
void nk_ui_alarm_ringing_set_active_stop_status(bool pending, bool failed);

// 登録した操作先・参照・時計タイマーを解除する。親画面の削除は呼び出し側が行う。
void nk_ui_alarm_ringing_reset(void);

// 登録されたアラームが鳴動中かを返す。
bool nk_ui_alarm_ringing_is_active(void);

// 停止とスヌーズの操作先を登録して、NT-03を開く。
bool nk_ui_alarm_ringing_open_with_snooze(const nk_alarm *alarm, int snooze_min,
                                          lv_event_cb_t on_stop,
                                          lv_event_cb_t on_snooze,
                                          void *userdata);

// 現在の鳴動画面について、スヌーズ予約中・失敗の表示を更新する。
void nk_ui_alarm_ringing_set_active_snooze_status(bool pending, bool failed);

#endif
