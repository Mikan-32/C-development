#include "nk_widgets.h"

#include "nk_app_state.h"
#include "nk_ux7.h"
#include "quality.h"

#include <stdio.h>
#include <string.h>

static lv_point_precise_t s_detail_stage_pts[32];
static lv_obj_t *s_modal_root = NULL;

static void axis_lbl(lv_obj_t *parent, const char *text, int32_t x, int32_t y, int edge) {
    lv_obj_t *label = nk_text(parent, text, NK_FS_CAPTION, false, NK_INK_3);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_translate_x(label, LV_PCT(edge < 0 ? 0 : edge > 0 ? -100 : -50), 0);
}

static void draw_hour_axis(lv_obj_t *parent, int32_t x, int32_t y, int32_t w) {
    static const char *const k_hours[] = {"23時", "0時", "1時", "2時", "3時",
                                          "4時",  "5時", "6時", "7時"};
    for (int i = 0; i <= 8; i++) {
        int edge = (i == 0 && x == 0) ? -1 : i == 8 ? 1 : 0;
        axis_lbl(parent, k_hours[i], x + i * w / 8, y, edge);
    }
}

static lv_color_t marker_color(nk_marker_type type) {
    switch (type) {
    case NK_MARKER_TURN:
        return NK_SERIES;
    case NK_MARKER_SNORE:
        return NK_SERIOUS;
    case NK_MARKER_NOISE:
        return NK_WARN;
    case NK_MARKER_SOUND:
        return NK_LIGHT;
    case NK_MARKER_CURTAIN:
        return NK_GOOD;
    case NK_MARKER_ALARM:
    default:
        return NK_BRAND;
    }
}

static lv_color_t tone_accent_color(nk_banner_tone tone) {
    switch (tone) {
    case NK_BANNER_SERIOUS:
        return NK_SERIOUS;
    case NK_BANNER_WARN:
        return NK_WARN;
    case NK_BANNER_INFO:
        return NK_GOOD;
    case NK_BANNER_PROGRESS:
    default:
        return NK_SERIES;
    }
}

static lv_color_t tone_surface_color(nk_banner_tone tone) {
    switch (tone) {
    case NK_BANNER_SERIOUS:
        return lv_color_hex(0x2B203A);
    case NK_BANNER_WARN:
        return lv_color_hex(0x2A263F);
    case NK_BANNER_INFO:
        return lv_color_hex(0x182B3E);
    case NK_BANNER_PROGRESS:
    default:
        return lv_color_hex(0x1D2554);
    }
}

/* 「!」丸アイコン（UX-7 の帯・注意の行・操作結果で共通利用） */
static lv_obj_t *make_badge_icon(lv_obj_t *parent, const char *symbol, lv_color_t accent) {
    lv_obj_t *icon = nk_rect(parent, nk_px(26), nk_px(26), NK_CARD, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(icon, nk_px(2), 0);
    lv_obj_set_style_border_color(icon, accent, 0);
    lv_obj_t *lbl = nk_text(icon, symbol, NK_FS_SMALL, true, accent);
    /* LV_SYMBOL_*（FontAwesome PUA 領域）は Montserrat 組み込みフォントで描画する */
    if (symbol != NULL && (unsigned char)symbol[0] >= 0xEFU) {
        lv_obj_set_style_text_font(lbl, nk_symbol_font(14), 0);
    }
    lv_obj_center(lbl);
    return icon;
}

/* 帯・注意の行の中に置く、押しやすいコンパクトな行動ボタン */
static lv_obj_t *make_compact_button(lv_obj_t *parent, const char *text, lv_color_t border_col,
                                     lv_color_t text_col) {
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, LV_SIZE_CONTENT, nk_px(38));
    lv_obj_set_style_min_width(btn, nk_px(48), 0);
    lv_obj_set_style_pad_hor(btn, nk_px(14), 0);
    lv_obj_set_style_pad_ver(btn, nk_px(6), 0);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, NK_CARD, 0);
    lv_obj_set_style_bg_color(btn, NK_SELECT, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(btn, nk_px(1), 0);
    lv_obj_set_style_border_color(btn, border_col, 0);
    lv_obj_set_ext_click_area(btn, nk_px(6));
    lv_obj_t *lbl = nk_text(btn, text, NK_FS_SMALL, true, text_col);
    lv_obj_center(lbl);
    return btn;
}

/* ---------------------------------------------------------------- 1. nk_banner */

lv_obj_t *nk_banner_create(lv_obj_t *parent, const nk_banner_config *cfg) {
    if (parent == NULL || cfg == NULL) {
        return NULL;
    }
    lv_color_t accent = tone_accent_color(cfg->tone);
    lv_color_t surface = tone_surface_color(cfg->tone);

    lv_obj_t *bar = nk_box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(bar, surface, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar, nk_px(14), 0);
    lv_obj_set_style_pad_all(bar, nk_px(12), 0);
    lv_obj_set_style_pad_row(bar, nk_px(8), 0);
    lv_obj_set_style_border_width(bar, nk_px(2), 0);
    lv_obj_set_style_border_color(bar, accent, 0);

    lv_obj_t *top = nk_box(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(top, nk_px(10), 0);

    if (cfg->tone == NK_BANNER_PROGRESS) {
        lv_obj_t *sp = lv_spinner_create(top);
        lv_obj_set_size(sp, nk_px(24), nk_px(24));
        lv_spinner_set_anim_params(sp, 1000, 200);
        lv_obj_set_style_arc_width(sp, nk_px(3), LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, nk_px(3), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, NK_CARD_2, LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, accent, LV_PART_INDICATOR);
    } else if (cfg->tone == NK_BANNER_INFO) {
        (void)make_badge_icon(top, LV_SYMBOL_OK, accent);
    } else {
        (void)make_badge_icon(top, "!", accent);
    }

    lv_obj_t *col = nk_box(top, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_style_pad_row(col, nk_px(3), 0);

    if (cfg->title != NULL && cfg->title[0] != '\0') {
        nk_wrap_text(col, cfg->title, NK_FS_BODY, true, NK_INK);
    }
    if (cfg->body != NULL && cfg->body[0] != '\0') {
        nk_wrap_text(col, cfg->body, NK_FS_SMALL, false, NK_INK_2);
    }

    if (cfg->on_dismiss != NULL) {
        lv_obj_t *close_lbl = nk_text(top, "×", NK_FS_TITLE, true, NK_INK_2);
        lv_obj_set_clickable(close_lbl, true);
        lv_obj_set_ext_click_area(close_lbl, nk_px(14));
        lv_obj_add_event_cb(close_lbl, cfg->on_dismiss, LV_EVENT_CLICKED, cfg->user_data);
    }

    if (cfg->action_text != NULL && cfg->action_text[0] != '\0') {
        lv_obj_t *act_row = nk_box(bar, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(act_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_left(act_row, nk_px(36), 0);
        if (cfg->action_is_button) {
            lv_obj_t *btn = make_compact_button(act_row, cfg->action_text, accent, NK_INK);
            if (cfg->on_action != NULL) {
                lv_obj_add_event_cb(btn, cfg->on_action, LV_EVENT_CLICKED, cfg->user_data);
            }
        } else {
            /* AI-2 3.3：押す先がない行動はボタンにせず文で示す */
            nk_wrap_text(act_row, cfg->action_text, NK_FS_SMALL, true, NK_BRAND);
        }
    }
    return bar;
}

lv_obj_t *nk_banner(lv_obj_t *parent, const char *text, bool warn) {
    nk_banner_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.tone = warn ? NK_BANNER_WARN : NK_BANNER_INFO;
    cfg.title = text;
    return nk_banner_create(parent, &cfg);
}

/* ---------------------------------------------------------------- 2. nk_notice_row */

lv_obj_t *nk_notice_row(lv_obj_t *parent, const nk_notice_row_config *cfg) {
    if (parent == NULL || cfg == NULL) {
        return NULL;
    }
    lv_color_t accent = tone_accent_color(cfg->tone);

    lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, nk_px(10), 0);
    lv_obj_set_style_pad_column(row, nk_px(10), 0);
    lv_obj_set_style_radius(row, nk_px(12), 0);
    lv_obj_set_style_bg_color(row, NK_CARD_2, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, nk_px(1), 0);
    lv_obj_set_style_border_color(row, accent, 0);

    (void)make_badge_icon(row, "!", accent);

    lv_obj_t *col = nk_box(row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_style_pad_row(col, nk_px(2), 0);
    if (cfg->title != NULL && cfg->title[0] != '\0') {
        nk_wrap_text(col, cfg->title, NK_FS_SMALL + 1, true, NK_INK);
    }
    if (cfg->body != NULL && cfg->body[0] != '\0') {
        nk_wrap_text(col, cfg->body, NK_FS_CAPTION, false, NK_INK_2);
    }

    if (cfg->action_text != NULL && cfg->action_text[0] != '\0') {
        lv_obj_t *btn = make_compact_button(row, cfg->action_text, NK_BRAND, NK_BRAND);
        if (cfg->on_action != NULL) {
            lv_obj_add_event_cb(btn, cfg->on_action, LV_EVENT_CLICKED, cfg->user_data);
        }
    }
    return row;
}

/* ---------------------------------------------------------------- 3. nk_op_result */

lv_obj_t *nk_op_result(lv_obj_t *parent, const nk_op_result_config *cfg) {
    if (parent == NULL || cfg == NULL) {
        return NULL;
    }

    lv_color_t border_col = NK_CARD_2;
    lv_color_t bg_col = NK_CARD;
    if (cfg->state == NK_OP_RESULT_PENDING) {
        border_col = NK_SERIES;
        bg_col = tone_surface_color(NK_BANNER_PROGRESS);
    } else if (cfg->state == NK_OP_RESULT_OK) {
        border_col = NK_GOOD;
        bg_col = tone_surface_color(NK_BANNER_INFO);
    } else if (cfg->state == NK_OP_RESULT_FAILED) {
        border_col = NK_SERIOUS;
        bg_col = tone_surface_color(NK_BANNER_SERIOUS);
    } else if (cfg->state == NK_OP_RESULT_UNCONFIRMED) {
        border_col = NK_WARN;
        bg_col = tone_surface_color(NK_BANNER_WARN);
    }

    lv_obj_t *box = nk_box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(box, bg_col, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, nk_px(12), 0);
    lv_obj_set_style_pad_all(box, nk_px(12), 0);
    lv_obj_set_style_pad_row(box, nk_px(10), 0);
    lv_obj_set_style_border_width(box, cfg->state == NK_OP_RESULT_IDLE ? nk_px(1) : nk_px(2), 0);
    lv_obj_set_style_border_color(box, border_col, 0);

    lv_obj_t *row = nk_box(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, nk_px(10), 0);

    const char *msg = cfg->message != NULL ? cfg->message : "";

    switch (cfg->state) {
    case NK_OP_RESULT_PENDING: {
        lv_obj_t *sp = lv_spinner_create(row);
        lv_obj_set_size(sp, nk_px(22), nk_px(22));
        lv_spinner_set_anim_params(sp, 1000, 200);
        lv_obj_set_style_arc_width(sp, nk_px(3), LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, nk_px(3), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, NK_CARD_2, LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, NK_SERIES, LV_PART_INDICATOR);
        lv_obj_set_flex_grow(nk_wrap_text(row, msg[0] != '\0' ? msg : "カーテンに伝えています",
                                          NK_FS_BODY, true, NK_INK),
                             1);
        nk_pill(row, cfg->accepted ? "動作中" : "依頼中", NK_SERIES, false);
        break;
    }
    case NK_OP_RESULT_OK:
        (void)make_badge_icon(row, LV_SYMBOL_OK, NK_GOOD);
        lv_obj_set_flex_grow(nk_wrap_text(row, msg[0] != '\0' ? msg : "開けました（確認済み）",
                                          NK_FS_BODY, true, NK_INK),
                             1);
        nk_pill(row, "確認済み", NK_GOOD, false);
        break;
    case NK_OP_RESULT_FAILED:
        (void)make_badge_icon(row, "!", NK_SERIOUS);
        lv_obj_set_flex_grow(nk_wrap_text(row, msg[0] != '\0' ? msg : "開けられませんでした",
                                          NK_FS_SMALL + 1, true, NK_SERIOUS),
                             1);
        nk_pill(row, "失敗", NK_SERIOUS, false);
        break;
    case NK_OP_RESULT_UNCONFIRMED:
        (void)make_badge_icon(row, "!", NK_WARN);
        lv_obj_set_flex_grow(
            nk_wrap_text(row,
                         msg[0] != '\0' ? msg : "命令は届きましたが、動いたか確認できませんでした",
                         NK_FS_SMALL + 1, true, NK_WARN),
            1);
        nk_pill(row, "未確認", NK_WARN, false);
        break;
    case NK_OP_RESULT_IDLE:
    default:
        nk_wrap_text(row, msg[0] != '\0' ? msg : "まだ操作していません", NK_FS_BODY, false,
                     NK_INK_2);
        break;
    }

    if ((cfg->primary_btn_text != NULL && cfg->primary_btn_text[0] != '\0') ||
        (cfg->secondary_btn_text != NULL && cfg->secondary_btn_text[0] != '\0')) {
        lv_obj_t *act = nk_box(box, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(act, nk_px(8), 0);
        if (cfg->primary_btn_text != NULL && cfg->primary_btn_text[0] != '\0') {
            lv_obj_t *b1 = nk_button(act, cfg->primary_btn_text, false);
            lv_obj_set_flex_grow(b1, 1);
            lv_obj_set_height(b1, nk_px(44));
            if (cfg->on_primary != NULL) {
                lv_obj_add_event_cb(b1, cfg->on_primary, LV_EVENT_CLICKED, cfg->primary_data);
            }
        }
        if (cfg->secondary_btn_text != NULL && cfg->secondary_btn_text[0] != '\0') {
            lv_obj_t *b2 = nk_button(act, cfg->secondary_btn_text, false);
            lv_obj_set_flex_grow(b2, 1);
            lv_obj_set_height(b2, nk_px(44));
            if (cfg->on_secondary != NULL) {
                lv_obj_add_event_cb(b2, cfg->on_secondary, LV_EVENT_CLICKED, cfg->secondary_data);
            }
        }
    }

    return box;
}

/* ---------------------------------------------------------------- 4. nk_empty */

lv_obj_t *nk_empty(lv_obj_t *parent, const nk_empty_config *cfg) {
    if (parent == NULL || cfg == NULL) {
        return NULL;
    }

    if (cfg->style == NK_EMPTY_INLINE) {
        /* 記録がないことは失敗として見せず、オレンジの帯を使わずに 1 行で事実を書く */
        lv_obj_t *row = nk_card(parent);
        lv_obj_set_style_border_width(row, nk_px(1), 0);
        lv_obj_set_style_border_color(row, NK_CARD_2, 0);
        const char *txt = (cfg->title != NULL && cfg->title[0] != '\0') ? cfg->title : cfg->body;
        nk_wrap_text(row, txt != NULL ? txt : "この日の記録はありません", NK_FS_BODY, false,
                     NK_INK_2);
        return row;
    }

    lv_obj_t *card = nk_card(parent);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(card, nk_px(20), 0);
    lv_obj_set_style_pad_row(card, nk_px(10), 0);
    lv_obj_set_style_border_width(card, nk_px(1), 0);
    lv_obj_set_style_border_color(card, NK_CARD_2, 0);

    /* 夜・月のイラスト代わりのシンプルなエンブレム（LVGL 図形で描画） */
    lv_obj_t *emblem = nk_rect(card, nk_px(52), nk_px(52), NK_CARD_2, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(emblem, nk_px(2), 0);
    lv_obj_set_style_border_color(emblem, NK_SERIES, 0);
    lv_obj_t *moon = nk_rect(emblem, nk_px(24), nk_px(24), NK_SERIES, LV_RADIUS_CIRCLE);
    lv_obj_align(moon, LV_ALIGN_CENTER, nk_px(-2), 0);
    lv_obj_t *cut = nk_rect(emblem, nk_px(20), nk_px(20), NK_CARD_2, LV_RADIUS_CIRCLE);
    lv_obj_align(cut, LV_ALIGN_CENTER, nk_px(6), nk_px(-3));

    if (cfg->title != NULL && cfg->title[0] != '\0') {
        lv_obj_t *t = nk_wrap_text(card, cfg->title, NK_FS_TITLE, true, NK_INK);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (cfg->body != NULL && cfg->body[0] != '\0') {
        lv_obj_t *b = nk_wrap_text(card, cfg->body, NK_FS_SMALL + 1, false, NK_INK_2);
        lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (cfg->action_text != NULL && cfg->action_text[0] != '\0') {
        lv_obj_t *btn = nk_button(card, cfg->action_text, true);
        if (cfg->on_action != NULL) {
            lv_obj_add_event_cb(btn, cfg->on_action, LV_EVENT_CLICKED, cfg->user_data);
        }
    }
    return card;
}

/* ---------------------------------------------------------------- nk_hypnogram */

/* 欠損区間の斜線（ハッチング）を描画するコールバック（LVGL v9.6 標準描画 API） */
static void on_draw_gap_hatch(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (obj == NULL || layer == NULL) {
        return;
    }
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    int32_t w = lv_area_get_width(&coords);
    int32_t h = lv_area_get_height(&coords);
    if (w <= 2 || h <= 2) {
        return;
    }

    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = NK_SERIOUS;
    dsc.width = nk_px(2);
    dsc.opa = LV_OPA_60;

    const int32_t step = nk_px(8);
    for (int32_t d = -h; d < w + h; d += step) {
        int32_t x1 = coords.x1 + d;
        int32_t y1 = coords.y2;
        int32_t x2 = coords.x1 + d + h;
        int32_t y2 = coords.y1;

        if (x1 < coords.x1) {
            int32_t trim = coords.x1 - x1;
            x1 = coords.x1;
            y1 -= trim;
        }
        if (x2 > coords.x2) {
            int32_t trim = x2 - coords.x2;
            x2 = coords.x2;
            y2 += trim;
        }
        if (y1 >= coords.y1 && y2 <= coords.y2 && x1 <= coords.x2 && x2 >= coords.x1) {
            dsc.p1.x = x1;
            dsc.p1.y = y1;
            dsc.p2.x = x2;
            dsc.p2.y = y2;
            lv_draw_line(layer, &dsc);
        }
    }
}

lv_obj_t *nk_hypnogram_band(lv_obj_t *parent, const nk_sleep_record *rec) {
    const int32_t w = nk_card_inner_w();
    lv_obj_t *area = nk_rect(parent, w, nk_px(48), NK_CARD, 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);

    lv_obj_t *band = nk_rect(area, w, nk_px(28), NK_CARD_2, nk_px(4));
    if (rec != NULL) {
        int32_t cur = rec->in_bed_from;
        for (int i = 0; i < rec->segment_count; i++) {
            int32_t x0 = cur * w / NK_AXIS_MINUTES;
            int32_t x1 = (cur + rec->segments[i].minutes) * w / NK_AXIS_MINUTES;
            if (x1 > x0) {
                /* AI-6 1 章：INSUFFICIENT では深い・浅いを分けず 2 色（眠り／覚醒） */
                lv_color_t seg_col = nk_stage_color(rec->segments[i].stage);
                if (rec->quality == NK_QUALITY_INSUFFICIENT &&
                    rec->segments[i].stage != NK_STAGE_WAKE) {
                    seg_col = NK_LIGHT;
                }
                lv_obj_t *seg = nk_rect(band, x1 - x0, nk_px(28), seg_col, 0);
                lv_obj_set_pos(seg, x0, 0);
            }
            cur += rec->segments[i].minutes;
        }
        /* 欠損区間（取得なし）を斜線＋枠で重ねて表示（UX-7 ST-PARTIAL-GAP） */
        if (rec->gap_from_min >= 0 && rec->gap_to_min > rec->gap_from_min) {
            int32_t gx0 = rec->gap_from_min * w / NK_AXIS_MINUTES;
            int32_t gx1 = rec->gap_to_min * w / NK_AXIS_MINUTES;
            if (gx1 > gx0) {
                lv_obj_t *gap = nk_rect(band, gx1 - gx0, nk_px(28), NK_CARD, nk_px(2));
                lv_obj_set_pos(gap, gx0, 0);
                lv_obj_set_style_border_width(gap, nk_px(1), 0);
                lv_obj_set_style_border_color(gap, NK_SERIOUS, 0);
                lv_obj_add_event_cb(gap, on_draw_gap_hatch, LV_EVENT_DRAW_POST, NULL);
            }
        }
    }
    draw_hour_axis(area, 0, nk_px(32), w);
    return area;
}

lv_obj_t *nk_hypnogram_detail(lv_obj_t *parent, const nk_sleep_record *rec) {
    static const char *const k_levels[] = {"覚醒", "浅い", "深い"};
    const int32_t inner_w = nk_card_inner_w();
    const int32_t left = nk_px(36);
    const int32_t w = inner_w - left;
    const int32_t level_y[] = {nk_px(24), nk_px(58), nk_px(92)};

    lv_obj_t *area = nk_rect(parent, inner_w, nk_px(126), NK_CARD, 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);

    for (int i = 0; i < 3; i++) {
        lv_obj_t *lbl = nk_text(area, k_levels[i], NK_FS_CAPTION, false, NK_INK_3);
        lv_obj_set_pos(lbl, 0, level_y[i] - nk_px(8));
        lv_obj_set_pos(nk_rect(area, w, nk_px(1), NK_CARD_2, 0), left, level_y[i]);
    }

    if (rec != NULL) {
        for (int i = 0; i < rec->marker_count; i++) {
            int32_t mx = left + rec->markers[i].minute_from_23 * w / NK_AXIS_MINUTES;
            lv_obj_t *dot = nk_rect(area, nk_px(8), nk_px(8), marker_color(rec->markers[i].type),
                                    LV_RADIUS_CIRCLE);
            lv_obj_set_pos(dot, mx - nk_px(4), nk_px(4));
        }

        int32_t cur = rec->in_bed_from;
        int pts = 0;
        for (int i = 0; i < rec->segment_count && pts + 2 <= 32; i++) {
            int stage_idx = (int)rec->segments[i].stage;
            if (rec->quality == NK_QUALITY_INSUFFICIENT && stage_idx == (int)NK_STAGE_DEEP) {
                stage_idx = (int)NK_STAGE_LIGHT;
            }
            int32_t y = level_y[stage_idx];
            s_detail_stage_pts[pts].x = left + cur * w / NK_AXIS_MINUTES;
            s_detail_stage_pts[pts].y = y;
            cur += rec->segments[i].minutes;
            s_detail_stage_pts[pts + 1].x = left + cur * w / NK_AXIS_MINUTES;
            s_detail_stage_pts[pts + 1].y = y;
            pts += 2;
        }
        lv_obj_t *line = lv_line_create(area);
        lv_line_set_points(line, s_detail_stage_pts, (uint32_t)pts);
        lv_obj_set_style_line_width(line, nk_px(3), 0);
        lv_obj_set_style_line_color(line, NK_SERIES, 0);

        /* 欠損区間は斜線＋「計測なし」枠を重ねる（UX-7 ST-PARTIAL-GAP） */
        if (rec->gap_from_min >= 0 && rec->gap_to_min > rec->gap_from_min) {
            int32_t gx0 = left + rec->gap_from_min * w / NK_AXIS_MINUTES;
            int32_t gx1 = left + rec->gap_to_min * w / NK_AXIS_MINUTES;
            if (gx1 > gx0) {
                lv_obj_t *gap = nk_rect(area, gx1 - gx0, nk_px(76), NK_CARD, nk_px(4));
                lv_obj_set_pos(gap, gx0, nk_px(20));
                lv_obj_set_style_border_width(gap, nk_px(1), 0);
                lv_obj_set_style_border_color(gap, NK_SERIOUS, 0);
                lv_obj_add_event_cb(gap, on_draw_gap_hatch, LV_EVENT_DRAW_MAIN_END, NULL);
                lv_obj_t *lbl = nk_text(gap, "計測なし", NK_FS_CAPTION, true, NK_INK);
                lv_obj_set_style_bg_color(lbl, NK_CARD, 0);
                lv_obj_set_style_bg_opa(lbl, LV_OPA_90, 0);
                lv_obj_set_style_pad_hor(lbl, nk_px(4), 0);
                lv_obj_set_style_pad_ver(lbl, nk_px(2), 0);
                lv_obj_set_style_radius(lbl, nk_px(4), 0);
                lv_obj_center(lbl);
            }
        }
    }

    draw_hour_axis(area, left, nk_px(108), w);
    return area;
}

/* ---------------------------------------------------------------- nk_rhythm */

lv_obj_t *nk_rhythm(lv_obj_t *parent, const nk_sleep_record *const *week_days, int day_count) {
    static const char *const k_wd[] = {"月", "火", "水", "木", "金", "土", "日"};
    const int32_t inner_w = nk_card_inner_w();
    const int32_t left = nk_px(36);
    const int32_t w = inner_w - left;
    const int32_t h = nk_px(84); /* 21:00〜翌9:00（720分） */

    lv_obj_t *area = nk_rect(parent, inner_w, h + nk_px(22), NK_CARD, 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);

    axis_lbl(area, "21時", 0, 0, -1);
    axis_lbl(area, "3時", 0, h / 2 - nk_px(6), -1);
    axis_lbl(area, "9時", 0, h - nk_px(12), -1);

    for (int i = 0; i < day_count && i < 7; i++) {
        int32_t cx = left + (2 * i + 1) * w / 14;
        axis_lbl(area, k_wd[i], cx, h + nk_px(6), 0);

        const nk_sleep_record *rec = week_days != NULL ? week_days[i] : NULL;
        if (rec == NULL || rec->quality == NK_QUALITY_FAILED) {
            continue;
        }
        int32_t y0 = rec->bed_min_from_21 * h / 720;
        int32_t y1 = rec->wake_min_from_21 * h / 720;
        if (y0 < 0) {
            y0 = 0;
        }
        if (y1 > h) {
            y1 = h;
        }
        if (y1 > y0) {
            lv_obj_t *bar = nk_rect(area, nk_px(16), y1 - y0, NK_SERIES, nk_px(6));
            lv_obj_set_pos(bar, cx - nk_px(8), y0);
            if (rec->quality == NK_QUALITY_INSUFFICIENT) {
                lv_obj_set_style_bg_opa(bar, LV_OPA_50, 0);
            }
        }
    }
    return area;
}

/* ---------------------------------------------------------------- nk_advice_card */

static void on_open_advice_clicked(lv_event_t *e) {
    (void)e;
    nk_open_advice_list_ad01(nk_ui_store_latest());
}

lv_obj_t *nk_advice_card(lv_obj_t *parent, const char *caption, const char *text,
                         bool show_all_link) {
    lv_obj_t *card = nk_card(parent);
    lv_obj_t *head = nk_box(card, LV_FLEX_FLOW_ROW);
    lv_obj_t *cap = nk_text(head, caption, NK_FS_SMALL, false, NK_INK_3);
    lv_obj_set_flex_grow(cap, 1);

    if (show_all_link) {
        lv_obj_t *link = nk_text(head, "すべて見る >", NK_FS_CAPTION, true, NK_BRAND);
        lv_obj_set_clickable(link, true);
        lv_obj_set_ext_click_area(link, nk_px(12));
        lv_obj_add_event_cb(link, on_open_advice_clicked, LV_EVENT_CLICKED, NULL);
    }

    nk_wrap_text(card, text, NK_FS_BODY + 1, true, NK_INK);
    return card;
}

/* ---------------------------------------------------------------- モーダル・サブ画面 */

static void on_close_modal_clicked(lv_event_t *e) {
    (void)e;
    nk_modal_close();
}

void nk_modal_close(void) {
    if (s_modal_root != NULL) {
        lv_obj_delete(s_modal_root);
        s_modal_root = NULL;
    }
}

bool nk_modal_is_open(void) {
    return s_modal_root != NULL;
}

static lv_obj_t *create_modal_sheet(const char *title_text) {
    nk_modal_close();
    int32_t top_i = 0, bot_i = 0, left_i = 0, right_i = 0;
    nk_ui_get_safe_insets(&top_i, &bot_i, &left_i, &right_i);

    s_modal_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_modal_root);
    lv_obj_set_size(s_modal_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_modal_root, NK_BG, 0);
    lv_obj_set_style_bg_opa(s_modal_root, LV_OPA_90, 0);
    lv_obj_set_style_border_width(s_modal_root, 0, 0);
    lv_obj_set_style_pad_top(s_modal_root, top_i + nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_style_pad_bottom(s_modal_root, bot_i + nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_style_pad_left(s_modal_root, left_i + nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_style_pad_right(s_modal_root, right_i + nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_flex_flow(s_modal_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_modal_root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *panel = nk_card(s_modal_root);
    nk_wrap_text(panel, title_text, NK_FS_TITLE, true, NK_INK);
    return panel;
}

void nk_open_help_st03(void) {
    lv_obj_t *panel = create_modal_sheet("睡眠段階とスコアの見方（ST-03）");
    nk_wrap_text(panel,
                 "・深い睡眠：体と脳をしっかり休める時間帯です（推定値）。\n"
                 "・浅い睡眠：眠りの大半を占める標準的な睡眠段階です。\n"
                 "・覚醒：夜中に目が覚めた、または寝返りが多い時間帯です。\n"
                 "・斜線の枠：アプリ停止やセンサー未取得だった区間です。",
                 NK_FS_SMALL, false, NK_INK_2);
    lv_obj_t *close_btn = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

void nk_open_advice_list_ad01(const nk_sleep_record *rec) {
    lv_obj_t *panel = create_modal_sheet("今日のアドバイス一覧（AD-01）");
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    int ok_count = 0;
    int total = nk_ui_store_count();
    for (int i = 0; i < total; i++) {
        const nk_sleep_record *item = nk_ui_store_get(i);
        if (item != NULL && item->quality == NK_QUALITY_OK) {
            ok_count++;
        }
    }

    if (app.debug_state == NK_UX7_NOT_ENOUGH_NIGHTS || ok_count < 3) {
        nk_empty_config ecfg;
        memset(&ecfg, 0, sizeof(ecfg));
        ecfg.style = NK_EMPTY_INLINE;
        ecfg.title = nk_ux7_reason_info(10)->message;
        (void)nk_empty(panel, &ecfg);
    } else if (rec != NULL) {
        nk_text(panel, "根拠", NK_FS_CAPTION, false, NK_INK_3);
        nk_wrap_text(panel, rec->advice_basis, NK_FS_BODY, false, NK_INK);
        nk_text(panel, "提案（睡眠習慣）", NK_FS_CAPTION, false, NK_INK_3);
        nk_wrap_text(panel, rec->advice_habit, NK_FS_BODY, false, NK_INK);
        nk_text(panel, "提案（カーテン設定）", NK_FS_CAPTION, false, NK_INK_3);
        nk_wrap_text(panel, rec->advice_curtain, NK_FS_BODY, false, NK_INK);
    } else {
        nk_wrap_text(panel, "今夜おやすみを記録すると、翌朝からアドバイスが表示されます。",
                     NK_FS_BODY, false, NK_INK_2);
    }
    lv_obj_t *close_btn = nk_button(panel, "ホームへ戻る", true);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

static void on_mood_choice_clicked(lv_event_t *e) {
    int mood = (int)(intptr_t)lv_event_get_user_data(e);
    nk_ui_store_set_mood(mood);
    nk_modal_close();
    nk_ui_open(nk_ui_current());
}

void nk_open_morning_summary_nt04(void) {
    lv_obj_t *panel = create_modal_sheet("おはようございます（NT-04）");
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    if (app.analysis_state == NK_ANALYSIS_RUN_SAVING || app.debug_state == NK_UX7_SAVING) {
        nk_banner_config bcfg;
        memset(&bcfg, 0, sizeof(bcfg));
        bcfg.tone = NK_BANNER_PROGRESS;
        bcfg.title = "記録を保存しています";
        (void)nk_banner_create(panel, &bcfg);
    } else if (app.analysis_state == NK_ANALYSIS_RUN_ANALYZING ||
               app.debug_state == NK_UX7_ANALYZING) {
        nk_banner_config bcfg;
        memset(&bcfg, 0, sizeof(bcfg));
        bcfg.tone = NK_BANNER_PROGRESS;
        bcfg.title = "昨夜の記録を分析しています";
        bcfg.body = "前回の結果を表示しています";
        (void)nk_banner_create(panel, &bcfg);
    }

    nk_wrap_text(panel, "計測を終えました。今朝の目覚めはいかがですか？（飛ばすこともできます）",
                 NK_FS_BODY, false, NK_INK_2);
    lv_obj_t *row = nk_box(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, nk_px(8), 0);

    static const char *const k_moods[3] = {"すっきり", "ふつう", "ねむい"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = nk_button(row, k_moods[i], false);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_add_event_cb(b, on_mood_choice_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)(i + 1));
    }

    lv_obj_t *skip_btn = nk_button(panel, "ホームを見る", true);
    lv_obj_add_event_cb(skip_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

void nk_open_mood_picker(void) {
    lv_obj_t *panel = create_modal_sheet("目覚めの気分を記録");
    nk_wrap_text(panel, "今朝の目覚めの気分を選べます（スコアには影響しません）。", NK_FS_SMALL,
                 false, NK_INK_2);
    lv_obj_t *row = nk_box(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, nk_px(8), 0);

    static const char *const k_moods[3] = {"すっきり", "ふつう", "ねむい"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = nk_button(row, k_moods[i], false);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_add_event_cb(b, on_mood_choice_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)(i + 1));
    }

    lv_obj_t *cancel_btn = nk_button(panel, "キャンセル", false);
    lv_obj_add_event_cb(cancel_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

static void on_confirm_delete_clicked(lv_event_t *e) {
    (void)e;
    nk_ui_store_delete_selected();
    nk_modal_close();
    nk_ui_open(NK_UI_RECORD_DAY);
}

void nk_open_delete_confirm(void) {
    lv_obj_t *panel = create_modal_sheet("この夜の記録を削除しますか？");
    nk_wrap_text(panel, "削除すると元に戻せません。この夜の睡眠スコアと詳細データが消去されます。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *del_btn = nk_button(panel, "削除する", true);
    lv_obj_add_event_cb(del_btn, on_confirm_delete_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *cancel_btn = nk_button(panel, "キャンセル", false);
    lv_obj_add_event_cb(cancel_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

static void on_delete_all_records_clicked(lv_event_t *e) {
    (void)e;
    while (nk_ui_store_count() > 0) {
        nk_ui_store_delete_selected();
    }
    nk_modal_close();
    nk_ui_open(NK_UI_HOME);
}

static void on_modal_grant_mic(lv_event_t *e) {
    (void)e;
    nk_app_state_request_mic_permission();
    nk_modal_close();
    nk_ui_refresh();
}

void nk_open_privacy_modal(void) {
    lv_obj_t *panel = create_modal_sheet("データとプライバシー（ST-02）");
    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    if (!app.perm_mic || app.debug_state == NK_UX7_PERM_MIC) {
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_WARN;
        ncfg.title = "マイクがオフのため、いびきは記録されません";
        ncfg.action_text = "マイクを許可";
        ncfg.on_action = on_modal_grant_mic;
        (void)nk_notice_row(panel, &ncfg);
    }

    nk_wrap_text(panel,
                 "・生の音声は端末内で解析後すぐに破棄され、外部へ送信されません。\n"
                 "・保存された睡眠記録はいつでも削除できます。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *del_all = nk_button(panel, "すべての記録を削除する", false);
    lv_obj_add_event_cb(del_all, on_delete_all_records_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *close_btn = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

void nk_open_license_modal(void) {
    lv_obj_t *panel = create_modal_sheet("ライセンス表示（ST-04）");
    nk_wrap_text(panel,
                 "・LVGL (MIT License)\n"
                 "・SDL3 (zlib License)\n"
                 "・SQLite / SQLCipher (Public Domain / BSD-3-Clause)\n"
                 "・Noto Sans JP (SIL Open Font License 1.1)",
                 NK_FS_SMALL, false, NK_INK_2);
    lv_obj_t *close_btn = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

static void on_open_battery_opt_settings(lv_event_t *e) {
    (void)e;
    nk_app_state_open_system_settings("battery_optimization");
    nk_modal_close();
}

void nk_open_gap_reasons_modal(const nk_sleep_record *rec) {
    lv_obj_t *panel = create_modal_sheet("計測できなかった時間の理由");
    unsigned int bits = (rec != NULL && rec->reasons != 0) ? rec->reasons : NK_ANALYSIS_Q04;
    bool killed = (rec != NULL) ? rec->end_service_killed : true;

    /* AI-2 3.2：Q04・Q08 を先に出し、Q09 を最後に出す */
    if ((bits & NK_ANALYSIS_Q04) != 0 || bits == 0) {
        char q04_msg[128];
        nk_ux7_format_q04("3:10", "4:40", killed, q04_msg, sizeof(q04_msg));
        const nk_ai2_reason_info *r4 = nk_ux7_reason_info(4);
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_SERIOUS;
        ncfg.title = q04_msg;
        ncfg.body = "アプリが途中で止まると、その間は記録されません";
        ncfg.action_text = r4->next_text;
        ncfg.on_action = on_open_battery_opt_settings;
        (void)nk_notice_row(panel, &ncfg);
    }
    if ((bits & NK_ANALYSIS_Q08) != 0) {
        const nk_ai2_reason_info *r8 = nk_ux7_reason_info(8);
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_WARN;
        ncfg.title = r8->message;
        ncfg.body = "この時間帯はいびき・呼吸音を記録していません";
        (void)nk_notice_row(panel, &ncfg);
    }
    if ((bits & NK_ANALYSIS_Q09) != 0) {
        const nk_ai2_reason_info *r9 = nk_ux7_reason_info(9);
        nk_notice_row_config ncfg;
        memset(&ncfg, 0, sizeof(ncfg));
        ncfg.tone = NK_BANNER_SERIOUS;
        ncfg.title = r9->message;
        ncfg.body = r9->next_text;
        (void)nk_notice_row(panel, &ncfg);
    }

    lv_obj_t *close_btn = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

void nk_open_placement_check_modal(void) {
    lv_obj_t *panel = create_modal_sheet("置き方を確かめる（試し計測）");
    nk_wrap_text(panel,
                 "スマホを枕元のマットレスの上に、画面を上にして置いてください。\n"
                 "充電ケーブルをつなぐと、朝まで安定して記録できます。",
                 NK_FS_SMALL + 1, false, NK_INK_2);
    nk_banner_config ok_cfg;
    memset(&ok_cfg, 0, sizeof(ok_cfg));
    ok_cfg.tone = NK_BANNER_INFO;
    ok_cfg.title = "置き方は大丈夫です";
    ok_cfg.body = "（AI-2 4 章：10 秒間の試し計測の目安）";
    (void)nk_banner_create(panel, &ok_cfg);

    lv_obj_t *close_btn = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

static void on_open_curtain_from_modal(lv_event_t *e) {
    (void)e;
    nk_modal_close();
    nk_ui_open(NK_UI_CURTAIN_CONNECT);
}

static void on_resume_automode_from_modal(lv_event_t *e) {
    (void)e;
    nk_app_state_set_auto_paused(false, NULL);
    if (nk_app_state_get_debug_state() == NK_UX7_AUTO_PAUSED) {
        nk_app_state_set_debug_state(NK_UX7_NONE);
    }
    nk_modal_close();
    nk_ui_refresh();
}

void nk_open_auto_pause_guide_modal(const char *reason) {
    lv_obj_t *panel = create_modal_sheet("自動モード一時停止の直し方");
    char msg[160];
    (void)snprintf(msg, sizeof(msg), "理由：%s",
                   (reason != NULL && reason[0] != '\0') ? reason : "カーテンにつながりません");
    nk_wrap_text(panel, msg, NK_FS_BODY, true, NK_SERIOUS);
    nk_wrap_text(panel,
                 "1. ハブの電源とインターネット接続を確かめます。\n"
                 "2. カーテンとの接続設定（トークン・シークレット）を確認します。\n"
                 "3. 正確なアラームの許可がオンになっているか確認します。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *conn_btn = nk_button(panel, "接続を確かめる", true);
    lv_obj_add_event_cb(conn_btn, on_open_curtain_from_modal, LV_EVENT_CLICKED, NULL);

    lv_obj_t *resume_btn = nk_button(panel, "一時停止を解除する", false);
    lv_obj_add_event_cb(resume_btn, on_resume_automode_from_modal, LV_EVENT_CLICKED, NULL);

    lv_obj_t *close_btn = nk_button(panel, "閉じる", false);
    lv_obj_add_event_cb(close_btn, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}
