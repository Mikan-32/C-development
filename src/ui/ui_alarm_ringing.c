#include "ui_alarm_ringing.h"
#include "nk_app_state.h"
#include "ui_internal.h"

#include <stdio.h>

// 表示中の時計を更新する。時刻が未取得なら、そのことが分かる表示にする。
void nk_ui_alarm_ringing_set_clock(const nk_ui_alarm_ringing_view *view,
                                   const char *clock_text) {
  if (view == NULL || view->clock == NULL)
    return;

  const char *text =
      clock_text != NULL && clock_text[0] != '\0' ? clock_text : "--:--";

  lv_label_set_text(view->clock, text);
}

// 停止確認中は再操作を止め、停止失敗後は再操作できるようにする。
void nk_ui_alarm_ringing_set_stop_status(const nk_ui_alarm_ringing_view *view,
                                         bool pending, bool failed) {
  if (view == NULL || view->status == NULL || view->stop_button == NULL)
    return;

  const char *message;
  const char *button_text;
  lv_color_t color = NK_NIGHT_INK;

  if (pending) {
    message = "アラームの停止を確認しています";
    button_text = "停止中";
  } else if (!view->stop_connected) {
    message = "停止処理は接続待ちです";
    button_text = "止める";
  } else if (failed) {
    message = "停止できませんでした。もう一度操作してください";
    button_text = "もう一度止める";
    color = NK_SERIOUS;
  } else {
    message = "起床時刻になりました";
    button_text = "止める";
  }

  lv_label_set_text(view->status, message);
  lv_obj_set_style_text_color(view->status, color, 0);
  lv_label_set_text(lv_obj_get_child(view->stop_button, 0), button_text);

  if (pending || !view->stop_connected)
    lv_obj_add_state(view->stop_button, LV_STATE_DISABLED);
  else
    lv_obj_remove_state(view->stop_button, LV_STATE_DISABLED);
  // 操作中は、停止とスヌーズを同時に押せないようにする。
  if (view->snooze_button != NULL) {
    if (pending || !view->stop_connected)
      lv_obj_add_state(view->snooze_button, LV_STATE_DISABLED);
    else
      lv_obj_remove_state(view->snooze_button, LV_STATE_DISABLED);
  }
}

// 停止とスヌーズの状態をまとめて表示し、処理中の再操作を防ぐ。
static void set_operation_status(const nk_ui_alarm_ringing_view *view,
                                 bool stop_pending, bool stop_failed,
                                 bool snooze_pending, bool snooze_failed) {
  if (view == NULL)
    return;

  nk_ui_alarm_ringing_set_stop_status(view, stop_pending || snooze_pending,
                                      stop_failed);

  if (view->status == NULL || view->stop_button == NULL)
    return;

  if (snooze_pending) {
    lv_label_set_text(view->status, "スヌーズを予約しています");
    lv_label_set_text(lv_obj_get_child(view->stop_button, 0), "止める");
  } else if (snooze_failed && !stop_pending && !stop_failed &&
             view->stop_connected) {
    lv_label_set_text(
        view->status,
        "スヌーズを予約できませんでした。もう一度操作してください");
    lv_obj_set_style_text_color(view->status, NK_SERIOUS, 0);
  }
}

// アラームの状態を読み取り、時計・案内・停止ボタンを作る。
bool nk_ui_alarm_ringing_build(lv_obj_t *parent,
                               const nk_ui_alarm_ringing_config *config,
                               nk_ui_alarm_ringing_view *out_view) {
  if (parent == NULL || config == NULL || out_view == NULL ||
      config->alarm == NULL)
    return false;

  if (config->alarm->state != NK_ALARM_RINGING)
    return false;

  // スヌーズの操作先がある場合は、選択可能な分数だけを受け付ける。
  if (config->on_snooze != NULL && config->snooze_min != 5 &&
      config->snooze_min != 10 && config->snooze_min != 15)
    return false;

  nk_ui_alarm_ringing_view view = {0};

  view.root = nk_box(parent, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_grow(view.root, 1);
  lv_obj_set_flex_align(view.root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_bg_color(view.root, NK_NIGHT, 0);
  lv_obj_set_style_bg_opa(view.root, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(view.root, 24, 0);
  lv_obj_set_style_pad_row(view.root, 24, 0);
  lv_obj_set_scrollable(view.root, false);

  nk_text(view.root, "アラーム", NK_FS_TITLE, true, NK_NIGHT_INK);

  view.clock = nk_text(view.root, "", 68, true, NK_INK);

  view.status = nk_wrap_text(view.root, "", NK_FS_BODY, false, NK_NIGHT_INK);
  lv_obj_set_style_text_align(view.status, LV_TEXT_ALIGN_CENTER, 0);

  view.stop_button = nk_button(view.root, "止める", true);
  lv_obj_set_width(view.stop_button, LV_PCT(100));
  lv_obj_set_height(view.stop_button, 72);
  lv_obj_set_ext_click_area(view.stop_button, 8);
  lv_obj_set_style_opa(view.stop_button, LV_OPA_50, LV_STATE_DISABLED);

  view.stop_connected = config->on_stop != NULL;

  // ボタンは停止を依頼する。停止の確定と状態変更は呼び出し側が行う。
  if (view.stop_connected)
    lv_obj_add_event_cb(view.stop_button, config->on_stop, LV_EVENT_CLICKED,
                        config->userdata);

  // 操作先が接続され、残り回数がある場合だけスヌーズボタンを作る。
  if (config->on_snooze != NULL &&
      nk_alarm_can_snooze(config->alarm->used_count,
                          config->alarm->max_count)) {
    char text[96];
    int remaining = config->alarm->max_count - config->alarm->used_count;

    (void)snprintf(text, sizeof(text), "%d分後にもう一度（あと%d回）",
                   config->snooze_min, remaining);

    view.snooze_button = nk_button(view.root, text, false);
    lv_obj_set_width(view.snooze_button, LV_PCT(100));
    lv_obj_set_height(view.snooze_button, 56);
    lv_obj_set_style_opa(view.snooze_button, LV_OPA_50, LV_STATE_DISABLED);

    // ボタンは依頼だけを送り、使用回数の変更は実行制御へ任せる。
    lv_obj_add_event_cb(view.snooze_button, config->on_snooze, LV_EVENT_CLICKED,
                        config->userdata);
  }

  nk_ui_alarm_ringing_set_clock(&view, config->clock_text);
  set_operation_status(&view, config->stop_pending, config->stop_failed,
                       config->snooze_pending, config->snooze_failed);

  *out_view = view;
  return true;
}

// 表示中のアラームと、その画面の部品を保持する。
static nk_ui_alarm_ringing_config s_active_config;
static nk_ui_alarm_ringing_view s_active_view;
static lv_timer_t *s_clock_timer;

// 時計の更新タイマーを止め、参照を解除する。
static void stop_clock_timer(void) {
  if (s_clock_timer != NULL) {
    lv_timer_delete(s_clock_timer);
    s_clock_timer = NULL;
  }
}

// 画面が削除されたら、時計が削除済みの部品へ触れないようにする。
static void on_ringing_root_deleted(lv_event_t *event) {
  if (lv_event_get_target_obj(event) != s_active_view.root)
    return;

  stop_clock_timer();
  s_active_view = (nk_ui_alarm_ringing_view){0};
}

// 現在時刻を取得し、表示中の時計を更新する。
static void on_clock_tick(lv_timer_t *timer) {
  (void)timer;

  if (s_active_view.clock == NULL)
    return;

  char clock_text[16];
  nk_app_state_format_clock(nk_app_state_now_ms(), clock_text,
                            sizeof(clock_text));

  nk_ui_alarm_ringing_set_clock(&s_active_view, clock_text);
}

// 登録されたアラームが現在も鳴動中かを確認する。
bool nk_ui_alarm_ringing_is_active(void) {
  return s_active_config.alarm != NULL &&
         s_active_config.alarm->state == NK_ALARM_RINGING;
}

// 操作先と借りていた参照を解除し、残っている停止ボタンも無効にする。
void nk_ui_alarm_ringing_reset(void) {
  stop_clock_timer();

  if (s_active_view.stop_button != NULL) {
    if (s_active_config.on_stop != NULL)
      (void)lv_obj_remove_event_cb(s_active_view.stop_button,
                                   s_active_config.on_stop);

    lv_obj_add_state(s_active_view.stop_button, LV_STATE_DISABLED);
  }

  // 画面に残ったスヌーズボタンから、解除済みの操作先を呼ばせない。
  if (s_active_view.snooze_button != NULL) {
    if (s_active_config.on_snooze != NULL)
      (void)lv_obj_remove_event_cb(s_active_view.snooze_button,
                                   s_active_config.on_snooze);

    lv_obj_add_state(s_active_view.snooze_button, LV_STATE_DISABLED);
  }

  s_active_config = (nk_ui_alarm_ringing_config){0};
  s_active_view = (nk_ui_alarm_ringing_view){0};
}

// 停止操作だけを接続する。既存のPC確認画面からも使用する。
bool nk_ui_alarm_ringing_open(const nk_alarm *alarm, lv_event_cb_t on_stop,
                              void *userdata) {
  return nk_ui_alarm_ringing_open_with_snooze(alarm, 5, on_stop, NULL,
                                              userdata);
}

// 停止とスヌーズの操作先を登録し、共通UIの鳴動画面を開く。
bool nk_ui_alarm_ringing_open_with_snooze(const nk_alarm *alarm, int snooze_min,
                                          lv_event_cb_t on_stop,
                                          lv_event_cb_t on_snooze,
                                          void *userdata) {
  if (alarm == NULL || alarm->state != NK_ALARM_RINGING)
    return false;

  if (on_snooze != NULL && snooze_min != 5 && snooze_min != 10 &&
      snooze_min != 15)
    return false;

  nk_ui_alarm_ringing_reset();

  s_active_config = (nk_ui_alarm_ringing_config){.alarm = alarm,
                                                 .on_stop = on_stop,
                                                 .userdata = userdata,
                                                 .snooze_min = snooze_min,
                                                 .on_snooze = on_snooze};

  nk_ui_open(NK_UI_ALARM_RINGING);
  return true;
}

// 停止状態を保存し、画面を作り直した場合も表示を引き継ぐ。
void nk_ui_alarm_ringing_set_active_stop_status(bool pending, bool failed) {
  if (s_active_config.alarm == NULL)
    return;

  s_active_config.stop_pending = pending;
  s_active_config.stop_failed = failed;

  set_operation_status(
      &s_active_view, s_active_config.stop_pending, s_active_config.stop_failed,
      s_active_config.snooze_pending, s_active_config.snooze_failed);
}

// スヌーズの状態を保存し、画面を作り直した場合も表示を引き継ぐ。
void nk_ui_alarm_ringing_set_active_snooze_status(bool pending, bool failed) {
  if (s_active_config.alarm == NULL)
    return;

  s_active_config.snooze_pending = pending;
  s_active_config.snooze_failed = failed;

  set_operation_status(
      &s_active_view, s_active_config.stop_pending, s_active_config.stop_failed,
      s_active_config.snooze_pending, s_active_config.snooze_failed);
}

// 共通UIから呼ばれ、NT-03の画面を組み立てる。
void nk_build_alarm_ringing(lv_obj_t *page) {
  if (!nk_ui_alarm_ringing_is_active()) {
    nk_wrap_text(page, "アラームは鳴っていません", NK_FS_BODY, false, NK_INK_2);

    lv_obj_t *home = nk_button(page, "ホームへ", true);
    nk_on_click_open(home, NK_UI_HOME);
    return;
  }

  char clock_text[16];
  nk_app_state_format_clock(nk_app_state_now_ms(), clock_text,
                            sizeof(clock_text));

  nk_ui_alarm_ringing_config config = s_active_config;
  config.clock_text = clock_text;

  if (!nk_ui_alarm_ringing_build(page, &config, &s_active_view))
    return;

  lv_obj_add_event_cb(s_active_view.root, on_ringing_root_deleted,
                      LV_EVENT_DELETE, NULL);

  // 画面が存在する間だけ、1秒ごとに時計を更新する。
  s_clock_timer = lv_timer_create(on_clock_tick, 1000, NULL);
}
