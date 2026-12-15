/*
 * NT-01 睡眠モード、NT-02 計測中、アラームの設定（許可）（UX-6 / UX-7 準拠）
 */
#include "automode.h"
#include "curtain.h"
#include "nk_app_state.h"
#include "nk_ux7.h"
#include "nk_widgets.h"
#include "ui_internal.h"

#include <stdio.h>
#include <string.h>

static const char *night_wday_jp(int wday) {
    static const char *const k_names[7] = {"日", "月", "火", "水", "木", "金", "土"};
    if (wday < 0 || wday > 6) {
        return "日";
    }
    return k_names[wday];
}

static void check_line(lv_obj_t *card, const char *mark, lv_color_t color, const char *text) {
    lv_obj_t *row = nk_box(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *sym = nk_text(row, mark, NK_FS_BODY, false, color);
    lv_obj_set_style_text_font(sym, nk_symbol_font(14), 0);
    lv_obj_set_width(sym, nk_px(18));
    lv_obj_set_flex_grow(nk_wrap_text(row, text, NK_FS_SMALL + 1, false, NK_INK_2), 1);
}

static void night_mode_toggle(lv_obj_t *parent, bool alarm_selected) {
    lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_bg_color(row, NK_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(row, nk_px(4), 0);
    lv_obj_set_style_pad_column(row, nk_px(4), 0);

    static const char *const k_labels[2] = {"♪ 音楽", "アラーム"};
    for (int i = 0; i < 2; i++) {
        bool selected = (i == 1) == alarm_selected;
        lv_obj_t *half =
            nk_rect(row, 0, nk_px(38), selected ? NK_SELECT : NK_CARD, LV_RADIUS_CIRCLE);
        lv_obj_set_flex_grow(half, 1);
        lv_obj_set_style_border_width(half, selected ? nk_px(2) : 0, 0);
        lv_obj_set_style_border_color(half, NK_SERIES, 0);
        lv_obj_center(
            nk_text(half, k_labels[i], NK_FS_BODY, selected, selected ? NK_INK : NK_INK_2));
        if (!selected) {
            nk_on_click_open(half, i == 0 ? NK_UI_NIGHT : NK_UI_ALARM_SETTINGS);
        }
    }
}

static void on_grant_mic_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_request_mic_permission();
    nk_ui_refresh();
}

static void on_grant_notif_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_request_notif_permission();
    nk_ui_refresh();
}

static void on_open_fsi_settings_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_open_system_settings("fsi");
    nk_ui_refresh();
}

static void on_start_tracking_clicked(lv_event_t *e) {
    (void)e;
    (void)nk_curtain_init();
    (void)nk_automode_init();
    /* ADR-0009 動作 3: 「おやすみ」で計測を始めたら、カーテンを閉める */
    (void)nk_automode_on_sleep_start_async();
    nk_app_state_start_tracking();
    nk_ui_open(NK_UI_TRACKING);
}

static void sound_tiles(lv_obj_t *card) {
    static const char *const k_sounds[] = {"ホワイトノイズ", "雨", "ピンクノイズ", "波", "音楽",
                                           "ブラウンノイズ"};
    const int playing = 1;
    const int32_t tile_w = (nk_card_inner_w() - nk_px(8)) / 2;
    lv_obj_t *grid = nk_box(card, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, nk_px(8), 0);
    for (int i = 0; i < 6; i++) {
        bool on = i == playing;
        lv_obj_t *tile = nk_box(grid, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_size(tile, tile_w, nk_px(56));
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_hor(tile, nk_px(14), 0);
        lv_obj_set_style_pad_row(tile, 0, 0);
        lv_obj_set_style_radius(tile, nk_px(12), 0);
        lv_obj_set_style_bg_color(tile, on ? NK_SELECT : NK_CARD_2, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(tile, on ? nk_px(2) : 0, 0);
        lv_obj_set_style_border_color(tile, NK_BRAND, 0);
        nk_text(tile, k_sounds[i], NK_FS_BODY, true, NK_INK);
        if (on) {
            nk_text(tile, "再生中", NK_FS_CAPTION, false, NK_BRAND);
        }
    }
}

static void player(lv_obj_t *card) {
    lv_obj_t *row = nk_box(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, nk_px(14), 0);
    lv_obj_t *pause = nk_rect(row, nk_px(52), nk_px(52), NK_BRAND, LV_RADIUS_CIRCLE);
    lv_obj_t *pause_lbl = nk_text(pause, LV_SYMBOL_PAUSE, NK_FS_TITLE, true, NK_BRAND_INK);
    lv_obj_set_style_text_font(pause_lbl, nk_symbol_font(20), 0);
    lv_obj_center(pause_lbl);
    lv_obj_t *vol_lbl = nk_text(row, LV_SYMBOL_VOLUME_MID, NK_FS_BODY, false, NK_INK_2);
    lv_obj_set_style_text_font(vol_lbl, nk_symbol_font(16), 0);
    lv_obj_t *volume = lv_slider_create(row);
    lv_obj_set_height(volume, nk_px(6));
    lv_obj_set_flex_grow(volume, 1);
    lv_slider_set_value(volume, 45, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volume, NK_CARD_2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume, NK_BRAND, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume, NK_INK, LV_PART_KNOB);

    lv_obj_t *timers = nk_box(card, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(timers, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(timers, nk_px(8), 0);
    nk_chip(timers, "15分", false);
    nk_chip(timers, "30分", true);
    nk_chip(timers, "60分", false);
    nk_chip(timers, "朝まで", false);
}

/* ---------------------------------------------------------------- NT-01 睡眠モード */

void nk_build_night(lv_obj_t *page) {
    nk_app_state_refresh_battery();
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    char now_hm[16];
    nk_app_state_format_clock(app.now_ms, now_hm, sizeof(now_hm));

    lv_obj_t *head = nk_box(page, LV_FLEX_FLOW_ROW);
    nk_text(head, "睡眠モード", NK_FS_HEAD + 4, true, NK_INK);
    nk_text(head, now_hm, NK_FS_SMALL, false, NK_INK_2);

    night_mode_toggle(page, false);

    /* 今夜の確認（電池残量・マイク許可・通知許可の注意の行：UX-7 nk_notice_row） */
    bool show_bat_low = (app.battery_low_warning || app.debug_state == NK_UX7_BATTERY_LOW);
    bool show_perm_mic = (!app.perm_mic || app.debug_state == NK_UX7_PERM_MIC);
    bool show_perm_notif = (!app.perm_notif || app.debug_state == NK_UX7_PERM_NOTIF);

    lv_obj_t *check = nk_card(page);
    nk_card_title(check, "今夜の確認", NULL);

    if (show_bat_low) {
        int pct = (app.debug_state == NK_UX7_BATTERY_LOW && !app.battery_override)
                      ? 15
                      : (app.battery_pct >= 0 ? app.battery_pct : 15);
        char bat_title[64];
        (void)snprintf(bat_title, sizeof(bat_title), "電池が残り %d%% です", pct);
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_WARN;
        ncfg.title = bat_title;
        ncfg.body = "充電しながら計測すると、朝まで記録できます";
        (void)nk_notice_row(check, &ncfg);
    } else {
        char bat_ok[64];
        if (app.battery_pct >= 0) {
            (void)snprintf(bat_ok, sizeof(bat_ok), "電池 %d%%%s", app.battery_pct,
                           app.battery_charging ? "・充電中" : "");
        } else {
            (void)snprintf(bat_ok, sizeof(bat_ok), "電源接続中");
        }
        check_line(check, LV_SYMBOL_OK, NK_GOOD, bat_ok);
    }

    if (show_perm_mic) {
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_WARN;
        ncfg.title = "マイクがオフのため、いびきは記録されません";
        ncfg.action_text = "マイクを許可";
        ncfg.on_action = on_grant_mic_clicked;
        (void)nk_notice_row(check, &ncfg);
    } else {
        check_line(check, LV_SYMBOL_OK, NK_GOOD,
                   "マイク：いびきも記録します（録音は保存しません）");
    }

    if (show_perm_notif) {
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_WARN;
        ncfg.title = "通知がオフのため、計測中の表示とアラームの通知が出ません";
        ncfg.action_text = "通知を許可";
        ncfg.on_action = on_grant_notif_clicked;
        (void)nk_notice_row(check, &ncfg);
    }

    check_line(check, LV_SYMBOL_WARNING, NK_WARN, "枕元のマットレスの上に置いてください");

    /* 入眠サウンド */
    lv_obj_t *sound = nk_card(page);
    lv_obj_set_style_pad_row(sound, nk_px(12), 0);
    nk_card_title(sound, "入眠サウンド", "タイマー 30分");
    sound_tiles(sound);
    player(sound);

    (void)nk_curtain_init();
    (void)nk_automode_init();
    nk_automode_snapshot asnap;
    nk_automode_get_snapshot(&asnap);

    /* アラーム（タップでアラーム設定へ） */
    lv_obj_t *alarm = nk_card(page);
    char alarm_note[64];
    if (asnap.enabled && asnap.next_plan.has_alarm) {
        lv_snprintf(alarm_note, sizeof(alarm_note), "自動モードで %d:%02d にセット済み ›",
                    asnap.next_plan.alarm_local.hour, asnap.next_plan.alarm_local.min);
    } else {
        lv_snprintf(alarm_note, sizeof(alarm_note), "スヌーズ 5分・3回まで ›");
    }
    nk_card_title(alarm, "アラーム", alarm_note);
    lv_obj_t *row = nk_box(alarm, LV_FLEX_FLOW_ROW);
    lv_obj_t *when = nk_box(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_grow(when, 1);
    lv_obj_set_flex_align(when, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    char alarm_time[16];
    char alarm_day[32];
    if (asnap.next_plan.has_alarm) {
        lv_snprintf(alarm_time, sizeof(alarm_time), "%d:%02d", asnap.next_plan.alarm_local.hour,
                    asnap.next_plan.alarm_local.min);
        lv_snprintf(alarm_day, sizeof(alarm_day), "次回（%s）",
                    night_wday_jp(asnap.next_plan.alarm_local.wday));
    } else {
        lv_snprintf(alarm_time, sizeof(alarm_time), "7:00");
        lv_snprintf(alarm_day, sizeof(alarm_day), "あした");
    }
    nk_text(when, alarm_time, NK_FS_BIG + 4, true, NK_INK);
    nk_text(when, alarm_day, NK_FS_BODY, false, NK_INK_2);
    nk_switch(row, asnap.enabled ? asnap.next_plan.has_alarm : true);
    nk_on_click_open(alarm, NK_UI_ALARM_SETTINGS);

    /* 主ボタン：計測をはじめる（NT-02 へ遷移） */
    lv_obj_t *start_btn = nk_button(page, "計測をはじめる", true);
    lv_obj_add_event_cb(start_btn, on_start_tracking_clicked, LV_EVENT_CLICKED, NULL);
}

/* ---------------------------------------------------------------- NT-02 計測中 */

static void on_wake_long_pressed(lv_event_t *e) {
    (void)e;
    (void)nk_curtain_init();
    (void)nk_automode_init();
    /* ADR-0009 動作 4: アラームより前に「起きた」を押したら、その時点でカーテンを開ける */
    (void)nk_automode_on_wake_up_async();
    nk_app_state_stop_tracking();
    nk_ui_open(NK_UI_HOME);
    nk_open_morning_summary_nt04();
}

void nk_build_tracking(lv_obj_t *page) {
    nk_app_state_snapshot app;
    nk_app_state_get(&app);
    (void)nk_curtain_init();
    (void)nk_automode_init();
    nk_automode_snapshot asnap;
    nk_automode_get_snapshot(&asnap);

    /* 中断時は上部にオレンジの帯（「計測を再開する」ボタン付き：UX-7 ST-TRACKING-INTERRUPTED） */
    nk_ui_render_top_banner(page, NK_UI_TRACKING);

    lv_obj_t *center = nk_box(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(center, 1);
    lv_obj_set_flex_align(center, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(center, nk_px(18), 0);
    lv_obj_set_style_pad_ver(center, nk_px(36), 0);

    char clock_buf[16];
    if ((app.debug_state == NK_UX7_TRACKING || app.debug_state == NK_UX7_TRACKING_INTERRUPTED) &&
        app.time_offset_ms == 0) {
        (void)snprintf(clock_buf, sizeof(clock_buf), "23:41");
    } else {
        nk_app_state_format_clock(app.now_ms, clock_buf, sizeof(clock_buf));
    }

    /* 暗い部屋での見やすさ：NK_NIGHT 背景に NK_NIGHT_INK の大きな時計（UX-8 4 章） */
    nk_text(center, clock_buf, 68, true, NK_INK);

    int32_t elapsed_min = nk_app_state_tracking_elapsed_min();
    char dur_buf[32];
    nk_ui_format_duration(elapsed_min, dur_buf, sizeof(dur_buf));
    char status_line[64];
    if (app.tracking == NK_TRACK_INTERRUPTED || app.debug_state == NK_UX7_TRACKING_INTERRUPTED) {
        (void)snprintf(status_line, sizeof(status_line), "計測停止中・%s まで記録済み", dur_buf);
    } else {
        (void)snprintf(status_line, sizeof(status_line), "計測中・%s", dur_buf);
    }
    nk_text(center, status_line, NK_FS_TITLE, false, NK_NIGHT_INK);

    char wake_line[48];
    if (asnap.enabled && asnap.next_plan.has_alarm) {
        (void)snprintf(wake_line, sizeof(wake_line), "%d:%02d に起こします",
                       asnap.next_plan.alarm_local.hour, asnap.next_plan.alarm_local.min);
    } else {
        (void)snprintf(wake_line, sizeof(wake_line), "6:30 に起こします");
    }
    nk_text(center, wake_line, NK_FS_BODY, false, NK_NIGHT_INK);

    /* 誤操作防止のため長押しで起床（UX-6 2 章） */
    lv_obj_t *wake_btn = nk_button(center, "起きた（長押し）", false);
    lv_obj_set_size(wake_btn, nk_px(240), nk_px(56));
    lv_obj_set_style_bg_color(wake_btn, lv_color_hex(0x13172B), 0);
    lv_obj_set_style_border_color(wake_btn, NK_NIGHT_INK, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(wake_btn, 0), NK_INK, 0);
    lv_obj_add_event_cb(wake_btn, on_wake_long_pressed, LV_EVENT_LONG_PRESSED, NULL);

    nk_text(center, "戻るボタンでは終了しません（1 秒長押しで終了）", NK_FS_CAPTION, false,
            NK_NIGHT_INK);
}

/* ---------------------------------------------------------------- アラームの設定（許可） */

void nk_build_alarm_settings(lv_obj_t *page) {
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    lv_obj_t *head = nk_box(page, LV_FLEX_FLOW_ROW);
    nk_text(head, "睡眠モード", NK_FS_HEAD + 4, true, NK_INK);
    nk_text(head, "アラーム設定", NK_FS_SMALL, false, NK_INK_2);

    night_mode_toggle(page, true);

    /* 1 状態の帯：正確なアラームの許可がない（ST-PERM-EXACT-ALARM） */
    nk_ui_render_top_banner(page, NK_UI_ALARM_SETTINGS);

    /* 2・3 注意の行（通知・全画面通知）：UX-7 アラームの設定 */
    bool show_notif = (!app.perm_notif || app.debug_state == NK_UX7_PERM_NOTIF);
    bool show_fsi = (!app.perm_fsi || app.debug_state == NK_UX7_PERM_FSI);
    if (show_notif || show_fsi) {
        lv_obj_t *notice_card = nk_card(page);
        if (show_notif) {
            nk_notice_row_config ncfg;
            memset(&ncfg, 0, sizeof(ncfg));
            ncfg.tone = NK_BANNER_WARN;
            ncfg.title = "通知がオフのため、計測中の表示とアラームの通知が出ません";
            ncfg.action_text = "通知を許可";
            ncfg.on_action = on_grant_notif_clicked;
            (void)nk_notice_row(notice_card, &ncfg);
        }
        if (show_fsi) {
            nk_notice_row_config ncfg;
            memset(&ncfg, 0, sizeof(ncfg));
            ncfg.tone = NK_BANNER_WARN;
            ncfg.title = "ロック中は画面が出ず、通知で知らせます（音は鳴ります）";
            ncfg.action_text = "設定を開く";
            ncfg.on_action = on_open_fsi_settings_clicked;
            (void)nk_notice_row(notice_card, &ncfg);
        }
    }

    /* 4 アラーム本体（許可がオフでも一覧と設定はそのまま見られる：UX-7） */
    lv_obj_t *next_card = nk_card(page);
    lv_obj_set_flex_align(next_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(next_card, NK_CARD_2, 0);
    nk_text(next_card, "次のアラーム", NK_FS_SMALL, false, NK_INK_2);
    nk_text(next_card, "07:00", NK_FS_BIG + 6, true, NK_INK);

    lv_obj_t *days_card = nk_card(page);
    nk_card_title(days_card, "曜日を選ぶ", "スヌーズ 5分・3回まで");
    lv_obj_t *wd_row = nk_box(days_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(wd_row, nk_px(4), 0);
    static const char *const k_wds[7] = {"月", "火", "水", "木", "金", "土", "日"};
    for (int i = 0; i < 7; i++) {
        bool on = (i < 5);
        lv_obj_t *c =
            nk_rect(wd_row, nk_px(38), nk_px(38), on ? NK_SELECT : NK_CARD_2, LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(c, on ? nk_px(2) : 0, 0);
        lv_obj_set_style_border_color(c, NK_BRAND, 0);
        lv_obj_center(nk_text(c, k_wds[i], NK_FS_SMALL, on, on ? NK_INK : NK_INK_2));
    }
}
