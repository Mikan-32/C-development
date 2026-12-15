/*
 * HM-01 ホーム（UX-3 / UX-7 準拠）
 * 上から、状態の帯（最優先 1 つ）、結果、助言、今夜の準備、カーテン操作の順に置く
 */
#include "automode.h"
#include "curtain.h"
#include "nk_app_state.h"
#include "nk_ux7.h"
#include "nk_widgets.h"
#include "ui_internal.h"

#include <stdio.h>
#include <string.h>

static bool s_store_ready = false;

static void ensure_store(void) {
    if (!s_store_ready) {
        nk_ui_store_init();
        s_store_ready = true;
    }
}

/* 「睡眠時間 6時間38分」のような、見出しと値の 1 行 */
static void fact(lv_obj_t *parent, const char *caption, const char *value) {
    lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    nk_text(row, caption, NK_FS_SMALL, false, NK_INK_2);
    lv_obj_t *val = nk_text(row, value, NK_FS_BODY + 1, true, NK_INK);
    lv_obj_set_flex_grow(val, 1);
    lv_label_set_long_mode(val, LV_LABEL_LONG_MODE_WRAP);
}

static void on_help_clicked(lv_event_t *e) {
    (void)e;
    nk_open_help_st03();
}

static void on_open_night_clicked(lv_event_t *e) {
    (void)e;
    nk_ui_open(NK_UI_NIGHT);
}

static void on_open_gap_reasons_clicked(lv_event_t *e) {
    (void)e;
    nk_open_gap_reasons_modal(nk_ui_store_latest());
}

static void on_curtain_open_clicked(lv_event_t *e) {
    (void)e;
    (void)nk_curtain_init();
    (void)nk_automode_init();
    nk_curtain_snapshot csnap;
    nk_curtain_get_snapshot(&csnap);
    if (csnap.conn_state == NK_CURTAIN_CONN_CONNECTED) {
        (void)nk_curtain_open_async();
    } else {
        nk_automode_on_manual_curtain_action(false, 100);
    }
    nk_ui_store_operate_curtain(true);
    nk_ui_refresh();
}

static void on_curtain_close_clicked(lv_event_t *e) {
    (void)e;
    (void)nk_curtain_init();
    (void)nk_automode_init();
    nk_curtain_snapshot csnap;
    nk_curtain_get_snapshot(&csnap);
    if (csnap.conn_state == NK_CURTAIN_CONN_CONNECTED) {
        (void)nk_curtain_close_async();
    } else {
        nk_automode_on_manual_curtain_action(true, 0);
    }
    nk_ui_store_operate_curtain(false);
    nk_ui_refresh();
}

static void on_curtain_retry_clicked(lv_event_t *e) {
    (void)e;
    nk_curtain_snapshot csnap;
    nk_app_state_effective_curtain(&csnap);
    nk_ui_store_operate_curtain(csnap.target_open_pct >= 50);
    nk_ui_refresh();
}

static void on_curtain_check_clicked(lv_event_t *e) {
    (void)e;
    (void)nk_curtain_refresh_status();
    nk_ui_refresh();
}

static void on_open_curtain_connect(lv_event_t *e) {
    (void)e;
    nk_ui_open(NK_UI_CURTAIN_CONNECT);
}

static nk_op_result_state map_curtain_op(nk_curtain_op_state st) {
    switch (st) {
    case NK_CURTAIN_OP_PENDING:
        return NK_OP_RESULT_PENDING;
    case NK_CURTAIN_OP_CONFIRMED:
        return NK_OP_RESULT_OK;
    case NK_CURTAIN_OP_FAILED:
        return NK_OP_RESULT_FAILED;
    case NK_CURTAIN_OP_UNCONFIRMED:
        return NK_OP_RESULT_UNCONFIRMED;
    case NK_CURTAIN_OP_IDLE:
    default:
        return NK_OP_RESULT_IDLE;
    }
}

void nk_build_home(lv_obj_t *page) {
    ensure_store();
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    const nk_sleep_record *latest = nk_ui_store_latest();
    bool is_empty_first = (latest == NULL || app.debug_state == NK_UX7_EMPTY_FIRST);
    bool is_empty_day = (app.debug_state == NK_UX7_EMPTY_DAY);

    nk_ux7_state_id banner_st = nk_app_state_select_banner(NK_UI_HOME);
    bool dim_previous = (banner_st == NK_UX7_ANALYZING || banner_st == NK_UX7_ANALYSIS_FAILED);
    bool is_failed_night =
        (!is_empty_first && !is_empty_day &&
         (banner_st == NK_UX7_FAILED || (latest != NULL && latest->quality == NK_QUALITY_FAILED)));
    bool is_insufficient = (!is_empty_first && !is_empty_day && !is_failed_night &&
                            (banner_st == NK_UX7_INSUFFICIENT ||
                             (latest != NULL && latest->quality == NK_QUALITY_INSUFFICIENT)));

    /* 1・2 ヘッダー（ロゴと日付）とヘルプ */
    lv_obj_t *head = nk_box(page, LV_FLEX_FLOW_ROW);
    lv_obj_t *logo = nk_box(head, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(logo, LV_SIZE_CONTENT);
    nk_text(logo, "ねむのき", NK_FS_HEAD + 4, true, NK_INK);
    nk_text(logo,
            (!is_empty_first && latest != NULL) ? latest->morning_title : "まだ記録がありません",
            NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *help = nk_rect(head, nk_px(36), nk_px(36), NK_BG, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(help, nk_px(2), 0);
    lv_obj_set_style_border_color(help, NK_INK_2, 0);
    lv_obj_set_clickable(help, true);
    lv_obj_set_ext_click_area(help, nk_px(8));
    lv_obj_add_event_cb(help, on_help_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_center(nk_text(help, "?", NK_FS_TITLE, true, NK_INK_2));

    /* 3 状態の帯（画面上部に 1 つだけ：UX-7 優先順位に従う） */
    nk_ui_render_top_banner(page, NK_UI_HOME);

    /* 4 スコア・記録カード */
    if (is_empty_first) {
        /* ST-EMPTY-FIRST：記録がまだない（説明カード・オレンジ帯は使わない） */
        nk_empty_config ecfg;
        memset(&ecfg, 0, sizeof(ecfg));
        ecfg.style = NK_EMPTY_CARD;
        ecfg.title = "今夜から記録できます";
        ecfg.body = "寝る前に「おやすみ」を押してください";
        ecfg.action_text = "おやすみを始める";
        ecfg.on_action = on_open_night_clicked;
        (void)nk_empty(page, &ecfg);
    } else if (is_empty_day) {
        /* ST-EMPTY-DAY：その日の記録がない（1 行） */
        nk_empty_config ecfg;
        memset(&ecfg, 0, sizeof(ecfg));
        ecfg.style = NK_EMPTY_INLINE;
        ecfg.title = "この日の記録はありません";
        (void)nk_empty(page, &ecfg);
    } else if (is_failed_night) {
        /* ST-FAILED：スコア・段階は出さない（AI-2 1 章 / AI-6 1 章） */
        lv_obj_t *fcard = nk_card(page);
        lv_obj_t *ftop = nk_box(fcard, LV_FLEX_FLOW_ROW);
        nk_text(ftop, "昨夜の記録", NK_FS_BODY, false, NK_INK_2);
        nk_pill(ftop, "取得失敗", NK_SERIOUS, true);
        nk_wrap_text(fcard,
                     "スコアと睡眠段階は算出していません。取得できた時間のみ記録しています。",
                     NK_FS_SMALL, false, NK_INK_2);
        nk_on_click_open(nk_button(page, "詳しく見る", false), NK_UI_RECORD_DETAIL);
    } else {
        lv_obj_t *score = nk_card(page);
        lv_obj_set_style_border_width(score, nk_px(2), 0);
        lv_obj_set_style_border_color(score, is_insufficient ? NK_WARN : NK_SERIES, 0);
        if (dim_previous) {
            /* UX-7：分析中・分析失敗のあいだは前回の結果を薄く残す */
            lv_obj_set_style_opa(score, LV_OPA_50, 0);
        }

        lv_obj_t *top = nk_box(score, LV_FLEX_FLOW_ROW);
        nk_text(top, "睡眠スコア", NK_FS_BODY, false, NK_INK_2);
        if (dim_previous) {
            nk_pill(top, "前回の結果", NK_SERIES, false);
        } else if (is_insufficient) {
            nk_pill(top, "参考値", NK_WARN, false);
        } else {
            nk_pill(top, latest->score_label, NK_GOOD, false);
        }

        lv_obj_t *body = nk_box(score, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(body, nk_px(20), 0);
        nk_ring_styled(body, 96, latest->score >= 0 ? latest->score : 0, is_insufficient);

        lv_obj_t *facts = nk_box(body, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_grow(facts, 1);
        lv_obj_set_style_pad_row(facts, nk_px(6), 0);

        char sleep_buf[32];
        nk_ui_format_duration(latest->sleep_min, sleep_buf, sizeof(sleep_buf));
        fact(facts, "睡眠時間", sleep_buf);

        char span_buf[32];
        lv_snprintf(span_buf, sizeof(span_buf), "%s → %s", latest->bedtime, latest->wake_time);
        nk_wrap_text(facts, span_buf, NK_FS_BODY, false, NK_INK_2);

        char diff_buf[32];
        if (latest->score_diff == 999 || is_insufficient) {
            lv_snprintf(diff_buf, sizeof(diff_buf), "比較なし");
        } else if (latest->score_diff > -5 && latest->score_diff < 5) {
            lv_snprintf(diff_buf, sizeof(diff_buf), "ほぼ変わらず (%+d点)",
                        (int)latest->score_diff);
        } else {
            lv_snprintf(diff_buf, sizeof(diff_buf), "%+d点", (int)latest->score_diff);
        }
        fact(facts, "前日比", diff_buf);

        /* ST-PARTIAL-GAP：一部欠損がある場合は取得状況に 1 行＋「理由を見る」 */
        if (latest->gap_from_min >= 0 || app.debug_state == NK_UX7_PARTIAL_GAP) {
            lv_obj_t *gap_row = nk_box(score, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_top(gap_row, nk_px(6), 0);
            lv_obj_set_style_border_side(gap_row, LV_BORDER_SIDE_TOP, 0);
            lv_obj_set_style_border_width(gap_row, nk_px(1), 0);
            lv_obj_set_style_border_color(gap_row, NK_CARD_2, 0);
            char gap_txt[80];
            nk_ux7_format_q04("3:10", "4:40", false, gap_txt, sizeof(gap_txt));
            lv_obj_set_flex_grow(nk_wrap_text(gap_row, gap_txt, NK_FS_SMALL, false, NK_INK_2), 1);
            lv_obj_t *rlink = nk_text(gap_row, "理由を見る ›", NK_FS_SMALL, true, NK_BRAND);
            lv_obj_set_clickable(rlink, true);
            lv_obj_set_ext_click_area(rlink, nk_px(12));
            lv_obj_add_event_cb(rlink, on_open_gap_reasons_clicked, LV_EVENT_CLICKED, NULL);
        }

        /* 5 詳しく見る（分析中・失敗中は押せない：UX-7 改訂版） */
        lv_obj_t *detail_btn = nk_button(page, "詳しく見る", false);
        if (dim_previous) {
            lv_obj_add_state(detail_btn, LV_STATE_DISABLED);
            lv_obj_set_style_opa(detail_btn, LV_OPA_40, 0);
        } else {
            nk_on_click_open(detail_btn, NK_UI_RECORD_DETAIL);
        }
    }

    /* 6 AI フィードバック */
    const char *fb_text =
        "枕元のマットレスの上に、充電しながら置くと、記録が安定しやすくなります。";
    if (is_failed_night) {
        fb_text = "昨夜の計測データが不足していたため、今夜のアドバイスは作成していません。";
    } else if (!is_empty_first && latest != NULL) {
        fb_text = latest->short_advice;
    }
    lv_obj_t *fb_card = nk_advice_card(page, "AIフィードバック", fb_text, true);
    if (dim_previous) {
        lv_obj_set_style_opa(fb_card, LV_OPA_50, 0);
    }

    /* 7 今夜の目標と機器の接続状態（分析の失敗に関係なくそのまま使える：UX-7 改訂版） */
    nk_curtain_snapshot csnap;
    nk_app_state_effective_curtain(&csnap);

    const char *conn_txt = "未接続";
    lv_color_t conn_col = NK_INK_3;
    if (csnap.conn_state == NK_CURTAIN_CONN_CONNECTED) {
        conn_txt = "接続済み";
        conn_col = NK_GOOD;
    } else if (csnap.conn_state == NK_CURTAIN_CONN_CHECKING) {
        conn_txt = "確認中";
        conn_col = NK_WARN;
    } else if (csnap.conn_state == NK_CURTAIN_CONN_OFFLINE) {
        conn_txt = "つながりません";
        conn_col = NK_SERIOUS;
    }

    lv_obj_t *tonight = nk_card(page);
    lv_obj_set_flex_flow(tonight, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tonight, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    char goal_buf[32];
    lv_snprintf(goal_buf, sizeof(goal_buf), "就寝 %s", nk_ui_store_goal_bedtime());
    nk_stat(tonight, "今夜の目標", goal_buf, true);
    nk_rect(tonight, nk_px(1), nk_px(40), NK_CARD_2, 0);
    lv_obj_t *device = nk_stat(tonight, "機器の接続状態", conn_txt, true);
    lv_obj_set_style_text_color(lv_obj_get_child(device, 1), conn_col, 0);
    nk_on_click_open(device, NK_UI_BEDROOM);

    /* 8 カーテン操作（実制御・失敗や未確認を「成功」と見せない） */
    bool c_pending = (csnap.op_state == NK_CURTAIN_OP_PENDING);
    lv_obj_t *curtain = nk_box(page, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(curtain, nk_px(12), 0);

    lv_obj_t *open_btn = nk_button(curtain, "開ける", false);
    lv_obj_set_flex_grow(open_btn, 1);
    if (c_pending) {
        lv_obj_add_state(open_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(open_btn, LV_OPA_40, 0);
    } else {
        lv_obj_add_event_cb(open_btn, on_curtain_open_clicked, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *close_btn = nk_button(curtain, "閉じる", false);
    lv_obj_set_flex_grow(close_btn, 1);
    if (c_pending) {
        lv_obj_add_state(close_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(close_btn, LV_OPA_40, 0);
    } else {
        lv_obj_add_event_cb(close_btn, on_curtain_close_clicked, LV_EVENT_CLICKED, NULL);
    }

    /* 操作結果・失敗・未確認が画面に残る（トーストだけで済ませない） */
    if (csnap.op_state != NK_CURTAIN_OP_IDLE) {
        nk_op_result_config ocfg;
        memset(&ocfg, 0, sizeof(ocfg));
        ocfg.state = map_curtain_op(csnap.op_state);
        ocfg.accepted = csnap.command_accepted;
        ocfg.message = csnap.status_message;
        if (csnap.op_state == NK_CURTAIN_OP_FAILED) {
            ocfg.primary_btn_text = "もう一度";
            ocfg.on_primary = on_curtain_retry_clicked;
            ocfg.secondary_btn_text = "接続を確かめる";
            ocfg.on_secondary = on_open_curtain_connect;
        } else if (csnap.op_state == NK_CURTAIN_OP_UNCONFIRMED) {
            ocfg.primary_btn_text = "状態を確かめる";
            ocfg.on_primary = on_curtain_check_clicked;
        }
        (void)nk_op_result(page, &ocfg);
    }
}
