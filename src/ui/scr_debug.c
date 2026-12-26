/*
 * PC 版デバッグ設定（ADR-0011 段 4）：
 * UX-7 の全 24 状態の切り替え、AI-2 理由コード指定、時刻の早送り
 */
#include "nk_app_state.h"
#include "nk_ux7.h"
#include "nk_widgets.h"
#include "ui_alarm_ringing.h"
#include "ui_internal.h"

#include <stdio.h>

#if !defined(__ANDROID__)

// PCの画面確認だけで使うアラーム。実際の音やAndroidの予約は操作しない。
static nk_alarm s_preview_alarm;
static bool s_preview_fail_once;
static bool s_preview_queued;

// 停止成功を模擬し、イベント処理の次の周回でホームへ戻る。
static void finish_alarm_preview(void *unused) {
    (void)unused;
    (void)nk_alarm_stop(&s_preview_alarm);
    nk_ui_open(NK_UI_HOME);
    nk_ui_alarm_ringing_reset();
}

// 停止成功、または1回だけの停止失敗を模擬する。
static void on_preview_stop_clicked(lv_event_t *event) {
    (void)event;

    nk_ui_alarm_ringing_set_active_stop_status(true, false);

    if (s_preview_fail_once) {
        s_preview_fail_once = false;
        nk_ui_alarm_ringing_set_active_stop_status(false, true);
        return;
    }

    // ボタンのイベント処理中に画面を削除しないよう、切り替えを後へ回す。
    if (lv_async_call(finish_alarm_preview, NULL) != LV_RESULT_OK)
        nk_ui_alarm_ringing_set_active_stop_status(false, true);
}

// デバッグ画面のボタン処理が終わってから、鳴動画面を開く。
static void open_alarm_preview(void *unused) {
    (void)unused;
    s_preview_queued = false;

    if (nk_ui_current() != NK_UI_DEBUG || nk_ui_alarm_ringing_is_active())
        return;

    (void)nk_alarm_stop(&s_preview_alarm);

    if (!nk_alarm_start(&s_preview_alarm, 0))
        return;

    if (!nk_ui_alarm_ringing_open(&s_preview_alarm, on_preview_stop_clicked, NULL))
        (void)nk_alarm_stop(&s_preview_alarm);
}

// 選択された確認モードを保存して、画面を開く処理を予約する。
static void on_alarm_preview_requested(lv_event_t *event) {
    if (s_preview_queued || nk_ui_alarm_ringing_is_active())
        return;

    s_preview_fail_once = lv_event_get_user_data(event) != NULL;
    s_preview_queued = true;

    if (lv_async_call(open_alarm_preview, NULL) != LV_RESULT_OK)
        s_preview_queued = false;
}

#endif

static void on_ff_clicked(lv_event_t *e) {
    int mins = (int)(intptr_t)lv_event_get_user_data(e);
    nk_app_state_fast_forward_ms((int64_t)mins * INT64_C(60000));
    nk_ui_refresh();
}

static void on_clock_reset_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_reset_clock();
    nk_ui_refresh();
}

static void on_clear_debug_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_set_debug_state(NK_UX7_NONE);
    nk_app_state_set_debug_ai2_reason(0);
    nk_ui_open(NK_UI_HOME);
}

static void on_sim_interrupt_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_mark_tracking_interrupted("3:10〜4:40");
    nk_ui_open(NK_UI_HOME);
}

static void on_sim_analysis_fail_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_FAILED);
    nk_ui_open(NK_UI_HOME);
}

static void on_sim_battery_low_clicked(lv_event_t *e) {
    (void)e;
    nk_app_state_set_battery_override(true, 15, false);
    nk_ui_open(NK_UI_NIGHT);
}

static void on_ai2_reason_clicked(lv_event_t *e) {
    int q = (int)(intptr_t)lv_event_get_user_data(e);
    nk_app_state_set_debug_ai2_reason(q);
    nk_ui_refresh();
}

static void on_curtain_err_clicked(lv_event_t *e) {
    nk_curtain_api_error err = (nk_curtain_api_error)(intptr_t)lv_event_get_user_data(e);
    nk_app_state_set_debug_curtain_error(err);
    nk_ui_refresh();
}

static void on_ux7_state_clicked(lv_event_t *e) {
    nk_ux7_state_id st = (nk_ux7_state_id)(intptr_t)lv_event_get_user_data(e);
    nk_app_state_set_debug_state(st);
    const nk_ux7_state_meta *meta = nk_ux7_state_info(st);
    if (meta != NULL) {
        nk_ui_open(meta->default_screen);
    }
}

void nk_build_debug(lv_obj_t *page) {
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    nk_header(page, "設定", "デバッグ設定（UX-7）");
#if !defined(__ANDROID__)
    // 鳴動画面の通常動作と、停止失敗後の再操作を確認する。
    lv_obj_t *alarm_card = nk_card(page);
    nk_card_title(alarm_card, "アラーム鳴動画面（NT-03）", "PC画面確認用");

    lv_obj_t *normal = nk_button(alarm_card, "鳴動画面を開く", false);
    lv_obj_add_event_cb(normal, on_alarm_preview_requested, LV_EVENT_CLICKED, NULL);

    lv_obj_t *failed = nk_button(alarm_card, "停止が1回失敗する画面を開く", false);
    lv_obj_add_event_cb(failed, on_alarm_preview_requested, LV_EVENT_CLICKED, (void *)(intptr_t)1);
#endif

    /* 1 時刻の早送り（ADR-0011） */
    lv_obj_t *clk_card = nk_card(page);
    nk_card_title(clk_card, "時刻の早送り（PC 検証用）", "F6/F7/F8 でも操作可");
    char now_hm[16];
    nk_app_state_format_clock(app.now_ms, now_hm, sizeof(now_hm));
    int64_t off_min = app.time_offset_ms / INT64_C(60000);
    char clk_line[64];
    (void)snprintf(clk_line, sizeof(clk_line), "仮想時刻：%s（進み %+lld 分）", now_hm,
                   (long long)off_min);
    nk_text(clk_card, clk_line, NK_FS_BODY, true, NK_INK);

    lv_obj_t *ff_row = nk_box(clk_card, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(ff_row, 6, 0);
    static const struct {
        const char *lbl;
        int mins;
    } k_steps[] = {{"+15分", 15}, {"+1時間", 60}, {"+6時間", 360}};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = nk_button(ff_row, k_steps[i].lbl, false);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_height(b, 40);
        lv_obj_add_event_cb(b, on_ff_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)k_steps[i].mins);
    }
    lv_obj_t *b_rst = nk_button(clk_card, "時刻をリセット", false);
    lv_obj_set_height(b_rst, 40);
    lv_obj_add_event_cb(b_rst, on_clock_reset_clicked, LV_EVENT_CLICKED, NULL);

    /* 2 実行時の例外イベント模擬（SDL_PushEvent 経由） */
    lv_obj_t *sim_card = nk_card(page);
    nk_card_title(sim_card, "例外状態の模擬", "通常動作の確認用");
    lv_obj_t *b_int = nk_button(sim_card, "計測中断（SERVICE_KILLED）を発生", false);
    lv_obj_set_height(b_int, 42);
    lv_obj_add_event_cb(b_int, on_sim_interrupt_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *b_af = nk_button(sim_card, "分析失敗（Q11）を発生", false);
    lv_obj_set_height(b_af, 42);
    lv_obj_add_event_cb(b_af, on_sim_analysis_fail_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *b_bat = nk_button(sim_card, "電池残量 15%（充電なし）を模擬", false);
    lv_obj_set_height(b_bat, 42);
    lv_obj_add_event_cb(b_bat, on_sim_battery_low_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *b_norm = nk_button(sim_card, "デバッグ上書きを解除（通常モード）", true);
    lv_obj_add_event_cb(b_norm, on_clear_debug_clicked, LV_EVENT_CLICKED, NULL);

    /* 3 AI-2 理由コード・カーテン失敗理由の切替 */
    lv_obj_t *sub_card = nk_card(page);
    nk_card_title(sub_card, "AI-2 理由・カーテン失敗理由", "任意に切替");
    lv_obj_t *q_row = nk_box(sub_card, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(q_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(q_row, 6, 0);
    lv_obj_set_style_pad_column(q_row, 6, 0);
    static const int k_qs[] = {0, 2, 3, 4, 5, 6, 7, 8, 9};
    for (size_t i = 0; i < sizeof(k_qs) / sizeof(k_qs[0]); i++) {
        char q_lbl[12];
        if (k_qs[i] == 0) {
            (void)snprintf(q_lbl, sizeof(q_lbl), "自動");
        } else {
            (void)snprintf(q_lbl, sizeof(q_lbl), "Q%02d", k_qs[i]);
        }
        lv_obj_t *ch = nk_chip(q_row, q_lbl, app.debug_ai2_q == k_qs[i]);
        lv_obj_set_clickable(ch, true);
        lv_obj_add_event_cb(ch, on_ai2_reason_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)k_qs[i]);
    }

    lv_obj_t *ce_row = nk_box(sub_card, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(ce_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(ce_row, 6, 0);
    lv_obj_set_style_pad_column(ce_row, 6, 0);
    static const struct {
        const char *lbl;
        nk_curtain_api_error err;
    } k_cerrs[] = {{"通信不可", NK_CURTAIN_API_ERR_NETWORK},
                   {"認証 401", NK_CURTAIN_API_ERR_AUTH},
                   {"機器未応答", NK_CURTAIN_API_ERR_DEVICE},
                   {"回数上限", NK_CURTAIN_API_ERR_RATE_LIMIT}};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *ch = nk_chip(ce_row, k_cerrs[i].lbl, app.debug_curtain_err == k_cerrs[i].err);
        lv_obj_set_clickable(ch, true);
        lv_obj_add_event_cb(ch, on_curtain_err_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)k_cerrs[i].err);
    }

    /* 4 UX-7 全 24 状態の一覧 */
    lv_obj_t *list_card = nk_card(page);
    nk_card_title(list_card, "UX-7 全 24 状態を表示", "押すと該当画面へ");
    for (int i = 0; i < (int)NK_UX7_COUNT; i++) {
        const nk_ux7_state_meta *meta = nk_ux7_state_info((nk_ux7_state_id)i);
        if (meta == NULL) {
            continue;
        }
        bool active = (app.debug_state == meta->id);
        lv_obj_t *row = nk_box(list_card, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_ver(row, 8, 0);
        lv_obj_set_style_pad_hor(row, 8, 0);
        lv_obj_set_style_radius(row, 8, 0);
        if (active) {
            lv_obj_set_style_bg_color(row, NK_SELECT, 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        } else if (i > 0) {
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, NK_CARD_2, 0);
        }
        lv_obj_t *col = nk_box(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_grow(col, 1);
        char title_buf[96];
        (void)snprintf(title_buf, sizeof(title_buf), "%02d. %s", i + 1, meta->code);
        nk_text(col, title_buf, NK_FS_SMALL, true, active ? NK_BRAND : NK_INK);
        nk_text(col, meta->jp_name, NK_FS_CAPTION, false, NK_INK_2);
        nk_text(row, "›", NK_FS_TITLE, false, NK_INK_3);
        lv_obj_set_clickable(row, true);
        lv_obj_add_event_cb(row, on_ux7_state_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)meta->id);
    }
}
