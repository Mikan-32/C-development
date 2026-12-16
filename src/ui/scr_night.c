// NT-01の睡眠モード、NT-02の計測中画面、アラーム設定画面を組み立てる。
#include "automode.h"
#include "curtain.h"
#include "nk_app_state.h"
#include "nk_ux7.h"
#include "nk_widgets.h"
#include "ui_alarm.h"
#include "ui_internal.h"

#include <stdio.h>
#include <string.h>

// 日曜日を0とする曜日番号を、日本語の曜日名へ変換する。
static const char *night_wday_jp(int weekday) {
  static const char *const names[] = {"日", "月", "火", "水", "木", "金", "土"};

  if (weekday < 0 || weekday > 6)
    return "日";

  return names[weekday];
}

// 今夜の確認に使う、記号と説明文の行を作る。
static void check_line(lv_obj_t *card, const char *mark, lv_color_t color,
                       const char *text) {
  lv_obj_t *row = nk_box(card, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t *symbol = nk_text(row, mark, NK_FS_BODY, false, color);

  // LVGLの記号を収録したフォントを使い、四角い代替文字になるのを防ぐ。
  lv_obj_set_style_text_font(symbol, &lv_font_montserrat_14, 0);
  lv_obj_set_width(symbol, 18);

  lv_obj_set_flex_grow(
      nk_wrap_text(row, text, NK_FS_SMALL + 1, false, NK_INK_2), 1);
}

// 入眠サウンド画面とアラーム設定画面を切り替える部品を作る。
static void night_mode_toggle(lv_obj_t *parent, bool alarm_selected) {
  lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_bg_color(row, NK_CARD, 0);
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_pad_all(row, 4, 0);
  lv_obj_set_style_pad_column(row, 4, 0);

  static const char *const labels[] = {"♪ 音楽", "アラーム"};

  for (int i = 0; i < 2; i++) {
    bool selected = (i == 1) == alarm_selected;

    lv_obj_t *half =
        nk_rect(row, 0, 38, selected ? NK_SELECT : NK_CARD, LV_RADIUS_CIRCLE);

    lv_obj_set_flex_grow(half, 1);
    lv_obj_set_style_border_width(half, selected ? 2 : 0, 0);
    lv_obj_set_style_border_color(half, NK_SERIES, 0);

    lv_obj_center(nk_text(half, labels[i], NK_FS_BODY, selected,
                          selected ? NK_INK : NK_INK_2));

    if (!selected)
      nk_on_click_open(half, i == 0 ? NK_UI_NIGHT : NK_UI_ALARM_SETTINGS);
  }
}

// マイクの許可を依頼し、現在の画面を更新する。
static void on_grant_mic_clicked(lv_event_t *event) {
  (void)event;
  nk_app_state_request_mic_permission();
  nk_ui_refresh();
}

// 通知の許可を依頼し、現在の画面を更新する。
static void on_grant_notif_clicked(lv_event_t *event) {
  (void)event;
  nk_app_state_request_notif_permission();
  nk_ui_refresh();
}

// 全画面通知の設定画面を開き、現在の画面を更新する。
static void on_open_fsi_settings_clicked(lv_event_t *event) {
  (void)event;
  nk_app_state_open_system_settings("fsi");
  nk_ui_refresh();
}

// 実機用の操作が未登録の場合に、mainの計測開始処理を使う。
static void on_start_tracking_clicked(lv_event_t *event) {
  (void)event;
  (void)nk_curtain_init();
  (void)nk_automode_init();

  // mainの自動モードに、就寝開始時のカーテン操作を依頼する。
  (void)nk_automode_on_sleep_start_async();

  nk_app_state_start_tracking();
  nk_ui_open(NK_UI_TRACKING);
}

// 入眠サウンドの選択肢を表示する。再生状態は既存の見本表示を保持する。
static void sound_tiles(lv_obj_t *card) {
  static const char *const sounds[] = {
      "ホワイトノイズ", "雨", "ピンクノイズ", "波", "音楽", "ブラウンノイズ"};

  const int playing = 1;

  lv_obj_t *grid = nk_box(card, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_row(grid, 8, 0);

  for (int i = 0; i < 6; i++) {
    bool selected = i == playing;

    lv_obj_t *tile = nk_box(grid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(tile, (NK_CARD_INNER_W - 8) / 2, 56);
    lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_hor(tile, 14, 0);
    lv_obj_set_style_pad_row(tile, 0, 0);
    lv_obj_set_style_radius(tile, 12, 0);
    lv_obj_set_style_bg_color(tile, selected ? NK_SELECT : NK_CARD_2, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(tile, selected ? 2 : 0, 0);
    lv_obj_set_style_border_color(tile, NK_BRAND, 0);

    nk_text(tile, sounds[i], NK_FS_BODY, true, NK_INK);

    if (selected)
      nk_text(tile, "再生中", NK_FS_CAPTION, false, NK_BRAND);
  }
}

// 再生ボタン・音量・タイマーの表示部品を作る。
static void player(lv_obj_t *card) {
  lv_obj_t *row = nk_box(card, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(row, 14, 0);

  lv_obj_t *pause = nk_rect(row, 52, 52, NK_BRAND, LV_RADIUS_CIRCLE);
  lv_obj_t *pause_label =
      nk_text(pause, LV_SYMBOL_PAUSE, NK_FS_TITLE, true, NK_BRAND_INK);

  lv_obj_set_style_text_font(pause_label, &lv_font_montserrat_20, 0);
  lv_obj_center(pause_label);

  lv_obj_t *volume_label =
      nk_text(row, LV_SYMBOL_VOLUME_MID, NK_FS_BODY, false, NK_INK_2);
  lv_obj_set_style_text_font(volume_label, &lv_font_montserrat_16, 0);

  lv_obj_t *volume = lv_slider_create(row);
  lv_obj_set_height(volume, 6);
  lv_obj_set_flex_grow(volume, 1);
  lv_slider_set_value(volume, 45, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(volume, NK_CARD_2, LV_PART_MAIN);
  lv_obj_set_style_bg_color(volume, NK_BRAND, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(volume, NK_INK, LV_PART_KNOB);

  lv_obj_t *timers = nk_box(card, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(timers, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  nk_chip(timers, "15分", false);
  nk_chip(timers, "30分", true);
  nk_chip(timers, "60分", false);
  nk_chip(timers, "朝まで", false);
}

// 電池・許可・入眠サウンド・保存済みアラーム設定を表示する。
void nk_build_night(lv_obj_t *page) {
  nk_app_state_refresh_battery();

  nk_app_state_snapshot app;
  nk_app_state_get(&app);

  char now_text[16];
  nk_app_state_format_clock(app.now_ms, now_text, sizeof(now_text));

  lv_obj_t *head = nk_box(page, LV_FLEX_FLOW_ROW);
  nk_text(head, "睡眠モード", NK_FS_HEAD + 4, true, NK_INK);
  nk_text(head, now_text, NK_FS_SMALL, false, NK_INK_2);

  night_mode_toggle(page, false);

  bool show_battery_low =
      app.battery_low_warning || app.debug_state == NK_UX7_BATTERY_LOW;
  bool show_mic_permission =
      !app.perm_mic || app.debug_state == NK_UX7_PERM_MIC;
  bool show_notification_permission =
      !app.perm_notif || app.debug_state == NK_UX7_PERM_NOTIF;

  lv_obj_t *check = nk_card(page);
  nk_card_title(check, "今夜の確認", NULL);

  if (show_battery_low) {
    int battery_percent =
        (app.debug_state == NK_UX7_BATTERY_LOW && !app.battery_override)
            ? 15
            : (app.battery_pct >= 0 ? app.battery_pct : 15);

    char battery_title[64];
    (void)snprintf(battery_title, sizeof(battery_title), "電池が残り %d%% です",
                   battery_percent);

    nk_notice_row_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.tone = NK_BANNER_WARN;
    cfg.title = battery_title;
    cfg.body = "充電しながら計測すると、朝まで記録できます";
    (void)nk_notice_row(check, &cfg);
  } else {
    char battery_text[64];

    if (app.battery_pct >= 0)
      (void)snprintf(battery_text, sizeof(battery_text), "電池 %d%%%s",
                     app.battery_pct, app.battery_charging ? "・充電中" : "");
    else
      (void)snprintf(battery_text, sizeof(battery_text), "電源接続中");

    check_line(check, LV_SYMBOL_OK, NK_GOOD, battery_text);
  }

  if (show_mic_permission) {
    nk_notice_row_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.tone = NK_BANNER_WARN;
    cfg.title = "マイクがオフのため、いびきは記録されません";
    cfg.action_text = "マイクを許可";
    cfg.on_action = on_grant_mic_clicked;
    (void)nk_notice_row(check, &cfg);
  } else
    check_line(check, LV_SYMBOL_OK, NK_GOOD,
               "マイク：いびきも記録します（録音は保存しません）");

  if (show_notification_permission) {
    nk_notice_row_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.tone = NK_BANNER_WARN;
    cfg.title = "通知がオフのため、計測中の表示とアラームの通知が出ません";
    cfg.action_text = "通知を許可";
    cfg.on_action = on_grant_notif_clicked;
    (void)nk_notice_row(check, &cfg);
  }

  check_line(check, LV_SYMBOL_WARNING, NK_WARN,
             "枕元のマットレスの上に置いてください");

  lv_obj_t *sound = nk_card(page);
  lv_obj_set_style_pad_row(sound, 12, 0);
  nk_card_title(sound, "入眠サウンド", "タイマー 30分");
  sound_tiles(sound);
  player(sound);

  (void)nk_curtain_init();
  (void)nk_automode_init();

  nk_automode_snapshot asnap;
  nk_automode_get_snapshot(&asnap);

  // 自動モードの予約がある場合は、手動設定と区別して表示する。
  if (asnap.enabled && asnap.next_plan.has_alarm) {
    lv_obj_t *alarm = nk_card(page);
    nk_card_title(alarm, "自動モードの予約", NULL);

    char alarm_note[64];
    (void)snprintf(alarm_note, sizeof(alarm_note), "次回（%s） %d:%02d",
                   night_wday_jp(asnap.next_plan.alarm_local.wday),
                   asnap.next_plan.alarm_local.hour,
                   asnap.next_plan.alarm_local.min);

    nk_text(alarm, alarm_note, NK_FS_BODY, true, NK_INK);
    nk_on_click_open(alarm, NK_UI_AUTOMODE_SETUP);
  }

  // CS-8で保存した時刻・スヌーズ設定と、その編集操作を表示する。
  nk_ui_alarm_build_card(page);

  // 実機用の接続がある場合は、従来の計測画面への操作を優先する。
  lv_obj_t *start_button = nk_button(page, "計測をはじめる", true);

  if (!nk_bind_measurement_action(start_button))
    lv_obj_add_event_cb(start_button, on_start_tracking_clicked,
                        LV_EVENT_CLICKED, NULL);
}

// 起床操作を自動モードへ通知し、計測終了後の画面へ移動する。
static void on_wake_long_pressed(lv_event_t *event) {
  (void)event;
  (void)nk_curtain_init();
  (void)nk_automode_init();

  // mainの自動モードに、起床時のカーテン操作を依頼する。
  (void)nk_automode_on_wake_up_async();

  nk_app_state_stop_tracking();
  nk_ui_open(NK_UI_HOME);
  nk_open_morning_summary_nt04();
}

// mainの計測状態・時計・経過時間と、長押しの終了ボタンを表示する。
void nk_build_tracking(lv_obj_t *page) {
  nk_app_state_snapshot app;
  nk_app_state_get(&app);

  (void)nk_curtain_init();
  (void)nk_automode_init();

  nk_automode_snapshot asnap;
  nk_automode_get_snapshot(&asnap);

  // 中断状態なら、再開操作を含むバナーを表示する。
  nk_ui_render_top_banner(page, NK_UI_TRACKING);

  lv_obj_t *center = nk_box(page, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_grow(center, 1);
  lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(center, 18, 0);
  lv_obj_set_style_pad_ver(center, 36, 0);

  char clock_text[16];

  // デバッグ表示では既定時刻を使い、それ以外は現在時刻を表示する。
  if ((app.debug_state == NK_UX7_TRACKING ||
       app.debug_state == NK_UX7_TRACKING_INTERRUPTED) &&
      app.time_offset_ms == 0)
    (void)snprintf(clock_text, sizeof(clock_text), "23:41");
  else
    nk_app_state_format_clock(app.now_ms, clock_text, sizeof(clock_text));

  nk_text(center, clock_text, 68, true, NK_INK);

  int32_t elapsed_minutes = nk_app_state_tracking_elapsed_min();
  char duration_text[32];
  nk_ui_format_duration(elapsed_minutes, duration_text, sizeof(duration_text));

  char status_text[64];

  if (app.tracking == NK_TRACK_INTERRUPTED ||
      app.debug_state == NK_UX7_TRACKING_INTERRUPTED)
    (void)snprintf(status_text, sizeof(status_text),
                   "計測停止中・%s まで記録済み", duration_text);
  else
    (void)snprintf(status_text, sizeof(status_text), "計測中・%s",
                   duration_text);

  nk_text(center, status_text, NK_FS_TITLE, false, NK_NIGHT_INK);

  char wake_text[64];

  if (asnap.enabled && asnap.next_plan.has_alarm)
    (void)snprintf(wake_text, sizeof(wake_text), "%d:%02d に起こします",
                   asnap.next_plan.alarm_local.hour,
                   asnap.next_plan.alarm_local.min);
  else
    // 固定の見本時刻を、実際の予約時刻として表示しない。
    (void)snprintf(wake_text, sizeof(wake_text),
                   "アラーム設定をご確認ください");

  nk_text(center, wake_text, NK_FS_BODY, false, NK_NIGHT_INK);

  // 通常のタップでは終了させず、長押しで起床操作を受け付ける。
  lv_obj_t *wake_button = nk_button(center, "起きた（長押し）", false);
  lv_obj_set_size(wake_button, 240, 56);
  lv_obj_set_style_bg_color(wake_button, lv_color_hex(0x13172B), 0);
  lv_obj_set_style_border_color(wake_button, NK_NIGHT_INK, 0);
  lv_obj_set_style_text_color(lv_obj_get_child(wake_button, 0), NK_INK, 0);
  lv_obj_add_event_cb(wake_button, on_wake_long_pressed, LV_EVENT_LONG_PRESSED,
                      NULL);

  nk_text(center, "戻るボタンでは終了しません（長押しで終了）", NK_FS_CAPTION,
          false, NK_NIGHT_INK);
}

// 許可の案内と、CS-8で保存したアラーム設定の編集操作を表示する。
void nk_build_alarm_settings(lv_obj_t *page) {
  nk_app_state_snapshot app;
  nk_app_state_get(&app);

  lv_obj_t *head = nk_box(page, LV_FLEX_FLOW_ROW);
  nk_text(head, "睡眠モード", NK_FS_HEAD + 4, true, NK_INK);
  nk_text(head, "アラーム設定", NK_FS_SMALL, false, NK_INK_2);

  night_mode_toggle(page, true);

  // 正確なアラームの許可不足など、優先度の高い状態を表示する。
  nk_ui_render_top_banner(page, NK_UI_ALARM_SETTINGS);

  bool show_notification_permission =
      !app.perm_notif || app.debug_state == NK_UX7_PERM_NOTIF;
  bool show_full_screen_permission =
      !app.perm_fsi || app.debug_state == NK_UX7_PERM_FSI;

  if (show_notification_permission || show_full_screen_permission) {
    lv_obj_t *notice_card = nk_card(page);

    if (show_notification_permission) {
      nk_notice_row_config cfg;
      memset(&cfg, 0, sizeof(cfg));
      cfg.tone = NK_BANNER_WARN;
      cfg.title = "通知がオフのため、計測中の表示とアラームの通知が出ません";
      cfg.action_text = "通知を許可";
      cfg.on_action = on_grant_notif_clicked;
      (void)nk_notice_row(notice_card, &cfg);
    }

    if (show_full_screen_permission) {
      nk_notice_row_config cfg;
      memset(&cfg, 0, sizeof(cfg));
      cfg.tone = NK_BANNER_WARN;
      cfg.title = "ロック中は画面が出ず、通知で知らせます（音は鳴ります）";
      cfg.action_text = "設定を開く";
      cfg.on_action = on_open_fsi_settings_clicked;
      (void)nk_notice_row(notice_card, &cfg);
    }
  }

  // 固定の見本ではなく、保存済みの設定と編集操作を表示する。
  nk_ui_alarm_build_card(page);
}
