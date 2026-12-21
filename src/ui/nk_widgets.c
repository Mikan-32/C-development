#include "nk_widgets.h"

#include "nk_app_state.h"
#include "nk_ux7.h"
#include "quality.h"
#include "ui_internal.h"

#include <stdio.h>
#include <string.h>

// LVGLの線が参照するため、関数終了後も座標を保持する。
static lv_point_precise_t s_detail_stage_pts[32];

// 現在表示しているモーダルの最上位オブジェクト。
static lv_obj_t *s_modal_root = NULL;

// 時刻や曜日のラベルを、端の位置に合わせて配置する。
static void axis_lbl(lv_obj_t *parent, const char *text, int32_t x, int32_t y, int edge) {
    lv_obj_t *label = nk_text(parent, text, NK_FS_CAPTION, false, NK_INK_3);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_translate_x(label, LV_PCT(edge < 0 ? 0 : edge > 0 ? -100 : -50), 0);
}

// 23時から翌7時までの目盛りを描く。
static void draw_hour_axis(lv_obj_t *parent, int32_t x, int32_t y, int32_t w) {
    static const char *const hours[] = {"23時", "0時", "1時", "2時", "3時",
                                        "4時",  "5時", "6時", "7時"};

    for (int i = 0; i <= 8; i++) {
        int edge = (i == 0 && x == 0) ? -1 : i == 8 ? 1 : 0;
        axis_lbl(parent, hours[i], x + i * w / 8, y, edge);
    }
}

// 寝返り・音・アラームなどのイベントに対応する色を返す。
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

// 表示の重要度に対応する枠やアイコンの色を返す。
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

// 表示の重要度に対応する背景色を返す。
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

// 注意や成功を表す丸いアイコンを作る。
static lv_obj_t *make_badge_icon(lv_obj_t *parent, const char *symbol, lv_color_t accent) {
    lv_obj_t *icon = nk_rect(parent, 26, 26, NK_CARD, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(icon, 2, 0);
    lv_obj_set_style_border_color(icon, accent, 0);

    lv_obj_t *label = nk_text(icon, symbol, NK_FS_SMALL, true, accent);

    // LVGLの記号は、記号を収録した組み込みフォントで描く。
    if (symbol != NULL && (unsigned char)symbol[0] >= 0xEFU)
        lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);

    lv_obj_center(label);
    return icon;
}

// バナーや注意の行に配置する小さな操作ボタンを作る。
static lv_obj_t *make_compact_button(lv_obj_t *parent, const char *text, lv_color_t border_color,
                                     lv_color_t text_color) {
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, LV_SIZE_CONTENT, 38);
    lv_obj_set_style_min_width(button, 48, 0);
    lv_obj_set_style_pad_hor(button, 14, 0);
    lv_obj_set_style_pad_ver(button, 6, 0);
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(button, NK_CARD, 0);
    lv_obj_set_style_bg_color(button, NK_SELECT, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, border_color, 0);
    lv_obj_set_ext_click_area(button, 6);

    lv_obj_t *label = nk_text(button, text, NK_FS_SMALL, true, text_color);
    lv_obj_center(label);
    return button;
}

// 状態・説明・次の操作をまとめたバナーを作る。
lv_obj_t *nk_banner_create(lv_obj_t *parent, const nk_banner_config *cfg) {
    if (parent == NULL || cfg == NULL)
        return NULL;

    lv_color_t accent = tone_accent_color(cfg->tone);
    lv_color_t surface = tone_surface_color(cfg->tone);

    lv_obj_t *bar = nk_box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(bar, surface, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar, 14, 0);
    lv_obj_set_style_pad_all(bar, 12, 0);
    lv_obj_set_style_pad_row(bar, 8, 0);
    lv_obj_set_style_border_width(bar, 2, 0);
    lv_obj_set_style_border_color(bar, accent, 0);

    lv_obj_t *top = nk_box(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_column(top, 10, 0);

    if (cfg->tone == NK_BANNER_PROGRESS) {
        lv_obj_t *spinner = lv_spinner_create(top);
        lv_obj_set_size(spinner, 24, 24);
        lv_spinner_set_anim_params(spinner, 1000, 200);
        lv_obj_set_style_arc_width(spinner, 3, LV_PART_MAIN);
        lv_obj_set_style_arc_width(spinner, 3, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(spinner, NK_CARD_2, LV_PART_MAIN);
        lv_obj_set_style_arc_color(spinner, accent, LV_PART_INDICATOR);
    } else if (cfg->tone == NK_BANNER_INFO)
        (void)make_badge_icon(top, LV_SYMBOL_OK, accent);
    else
        (void)make_badge_icon(top, "!", accent);

    lv_obj_t *column = nk_box(top, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(column, 1);
    lv_obj_set_style_pad_row(column, 3, 0);

    if (cfg->title != NULL && cfg->title[0] != '\0')
        nk_wrap_text(column, cfg->title, NK_FS_BODY, true, NK_INK);

    if (cfg->body != NULL && cfg->body[0] != '\0')
        nk_wrap_text(column, cfg->body, NK_FS_SMALL, false, NK_INK_2);

    if (cfg->on_dismiss != NULL) {
        lv_obj_t *close_label = nk_text(top, "×", NK_FS_TITLE, true, NK_INK_2);
        lv_obj_set_clickable(close_label, true);
        lv_obj_set_ext_click_area(close_label, 14);
        lv_obj_add_event_cb(close_label, cfg->on_dismiss, LV_EVENT_CLICKED, cfg->user_data);
    }

    if (cfg->action_text != NULL && cfg->action_text[0] != '\0') {
        lv_obj_t *row = nk_box(bar, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_left(row, 36, 0);

        if (cfg->action_is_button) {
            lv_obj_t *button = make_compact_button(row, cfg->action_text, accent, NK_INK);

            if (cfg->on_action != NULL)
                lv_obj_add_event_cb(button, cfg->on_action, LV_EVENT_CLICKED, cfg->user_data);
        } else
            // 押す先がない行動は、ボタンではなく文章で示す。
            nk_wrap_text(row, cfg->action_text, NK_FS_SMALL, true, NK_BRAND);
    }

    return bar;
}

// 従来の文字列と注意フラグから、簡易バナーを作る。
lv_obj_t *nk_banner(lv_obj_t *parent, const char *text, bool warn) {
    nk_banner_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.tone = warn ? NK_BANNER_WARN : NK_BANNER_INFO;
    cfg.title = text;
    return nk_banner_create(parent, &cfg);
}

// カード内に説明と操作ボタンを横並びで配置する。
lv_obj_t *nk_notice_row(lv_obj_t *parent, const nk_notice_row_config *cfg) {
    if (parent == NULL || cfg == NULL)
        return NULL;

    lv_color_t accent = tone_accent_color(cfg->tone);
    lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);

    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(row, 10, 0);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_style_radius(row, 12, 0);
    lv_obj_set_style_bg_color(row, NK_CARD_2, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, accent, 0);

    (void)make_badge_icon(row, "!", accent);

    lv_obj_t *column = nk_box(row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(column, 1);
    lv_obj_set_style_pad_row(column, 2, 0);

    if (cfg->title != NULL && cfg->title[0] != '\0')
        nk_wrap_text(column, cfg->title, NK_FS_SMALL + 1, true, NK_INK);

    if (cfg->body != NULL && cfg->body[0] != '\0')
        nk_wrap_text(column, cfg->body, NK_FS_CAPTION, false, NK_INK_2);

    if (cfg->action_text != NULL && cfg->action_text[0] != '\0') {
        lv_obj_t *button = make_compact_button(row, cfg->action_text, NK_BRAND, NK_BRAND);

        if (cfg->on_action != NULL)
            lv_obj_add_event_cb(button, cfg->on_action, LV_EVENT_CLICKED, cfg->user_data);
    }

    return row;
}

// 操作の依頼中・成功・失敗・未確認を表示する。
lv_obj_t *nk_op_result(lv_obj_t *parent, const nk_op_result_config *cfg) {
    if (parent == NULL || cfg == NULL)
        return NULL;

    lv_color_t border_color = NK_CARD_2;
    lv_color_t background_color = NK_CARD;

    if (cfg->state == NK_OP_RESULT_PENDING) {
        border_color = NK_SERIES;
        background_color = tone_surface_color(NK_BANNER_PROGRESS);
    } else if (cfg->state == NK_OP_RESULT_OK) {
        border_color = NK_GOOD;
        background_color = tone_surface_color(NK_BANNER_INFO);
    } else if (cfg->state == NK_OP_RESULT_FAILED) {
        border_color = NK_SERIOUS;
        background_color = tone_surface_color(NK_BANNER_SERIOUS);
    } else if (cfg->state == NK_OP_RESULT_UNCONFIRMED) {
        border_color = NK_WARN;
        background_color = tone_surface_color(NK_BANNER_WARN);
    }

    lv_obj_t *box = nk_box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(box, background_color, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_set_style_pad_all(box, 12, 0);
    lv_obj_set_style_pad_row(box, 10, 0);
    lv_obj_set_style_border_width(box, cfg->state == NK_OP_RESULT_IDLE ? 1 : 2, 0);
    lv_obj_set_style_border_color(box, border_color, 0);

    lv_obj_t *row = nk_box(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 10, 0);

    const char *message = cfg->message != NULL ? cfg->message : "";

    switch (cfg->state) {
    case NK_OP_RESULT_PENDING: {
        lv_obj_t *spinner = lv_spinner_create(row);
        lv_obj_set_size(spinner, 22, 22);
        lv_spinner_set_anim_params(spinner, 1000, 200);
        lv_obj_set_style_arc_width(spinner, 3, LV_PART_MAIN);
        lv_obj_set_style_arc_width(spinner, 3, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(spinner, NK_CARD_2, LV_PART_MAIN);
        lv_obj_set_style_arc_color(spinner, NK_SERIES, LV_PART_INDICATOR);

        lv_obj_set_flex_grow(nk_wrap_text(row,
                                          message[0] != '\0' ? message : "カーテンに伝えています",
                                          NK_FS_BODY, true, NK_INK),
                             1);
        nk_pill(row, cfg->accepted ? "動作中" : "依頼中", NK_SERIES, false);
        break;
    }

    case NK_OP_RESULT_OK:
        (void)make_badge_icon(row, LV_SYMBOL_OK, NK_GOOD);
        lv_obj_set_flex_grow(nk_wrap_text(row,
                                          message[0] != '\0' ? message : "開けました（確認済み）",
                                          NK_FS_BODY, true, NK_INK),
                             1);
        nk_pill(row, "確認済み", NK_GOOD, false);
        break;

    case NK_OP_RESULT_FAILED:
        (void)make_badge_icon(row, "!", NK_SERIOUS);
        lv_obj_set_flex_grow(nk_wrap_text(row,
                                          message[0] != '\0' ? message : "開けられませんでした",
                                          NK_FS_SMALL + 1, true, NK_SERIOUS),
                             1);
        nk_pill(row, "失敗", NK_SERIOUS, false);
        break;

    case NK_OP_RESULT_UNCONFIRMED:
        (void)make_badge_icon(row, "!", NK_WARN);
        lv_obj_set_flex_grow(nk_wrap_text(row,
                                          message[0] != '\0'
                                              ? message
                                              : "命令は届きましたが、動いたか確認できませんでした",
                                          NK_FS_SMALL + 1, true, NK_WARN),
                             1);
        nk_pill(row, "未確認", NK_WARN, false);
        break;

    case NK_OP_RESULT_IDLE:
    default:
        nk_wrap_text(row, message[0] != '\0' ? message : "まだ操作していません", NK_FS_BODY, false,
                     NK_INK_2);
        break;
    }

    if ((cfg->primary_btn_text != NULL && cfg->primary_btn_text[0] != '\0') ||
        (cfg->secondary_btn_text != NULL && cfg->secondary_btn_text[0] != '\0')) {
        lv_obj_t *actions = nk_box(box, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(actions, 8, 0);

        if (cfg->primary_btn_text != NULL && cfg->primary_btn_text[0] != '\0') {
            lv_obj_t *button = nk_button(actions, cfg->primary_btn_text, false);
            lv_obj_set_flex_grow(button, 1);
            lv_obj_set_height(button, 44);

            if (cfg->on_primary != NULL)
                lv_obj_add_event_cb(button, cfg->on_primary, LV_EVENT_CLICKED, cfg->primary_data);
        }

        if (cfg->secondary_btn_text != NULL && cfg->secondary_btn_text[0] != '\0') {
            lv_obj_t *button = nk_button(actions, cfg->secondary_btn_text, false);
            lv_obj_set_flex_grow(button, 1);
            lv_obj_set_height(button, 44);

            if (cfg->on_secondary != NULL)
                lv_obj_add_event_cb(button, cfg->on_secondary, LV_EVENT_CLICKED,
                                    cfg->secondary_data);
        }
    }

    return box;
}

// 記録がない場合の説明と、必要に応じた操作ボタンを表示する。
lv_obj_t *nk_empty(lv_obj_t *parent, const nk_empty_config *cfg) {
    if (parent == NULL || cfg == NULL)
        return NULL;

    if (cfg->style == NK_EMPTY_INLINE) {
        // 記録がないことを失敗として見せず、短い文章で説明する。
        lv_obj_t *row = nk_card(parent);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, NK_CARD_2, 0);

        const char *text = (cfg->title != NULL && cfg->title[0] != '\0') ? cfg->title : cfg->body;

        nk_wrap_text(row, text != NULL ? text : "この日の記録はありません", NK_FS_BODY, false,
                     NK_INK_2);
        return row;
    }

    lv_obj_t *card = nk_card(parent);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_ver(card, 20, 0);
    lv_obj_set_style_pad_row(card, 10, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, NK_CARD_2, 0);

    // 円を重ねて、月の形を作る。
    lv_obj_t *emblem = nk_rect(card, 52, 52, NK_CARD_2, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(emblem, 2, 0);
    lv_obj_set_style_border_color(emblem, NK_SERIES, 0);

    lv_obj_t *moon = nk_rect(emblem, 24, 24, NK_SERIES, LV_RADIUS_CIRCLE);
    lv_obj_align(moon, LV_ALIGN_CENTER, -2, 0);

    lv_obj_t *cut = nk_rect(emblem, 20, 20, NK_CARD_2, LV_RADIUS_CIRCLE);
    lv_obj_align(cut, LV_ALIGN_CENTER, 6, -3);

    if (cfg->title != NULL && cfg->title[0] != '\0') {
        lv_obj_t *title = nk_wrap_text(card, cfg->title, NK_FS_TITLE, true, NK_INK);
        lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    }

    if (cfg->body != NULL && cfg->body[0] != '\0') {
        lv_obj_t *body = nk_wrap_text(card, cfg->body, NK_FS_SMALL + 1, false, NK_INK_2);
        lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
    }

    if (cfg->action_text != NULL && cfg->action_text[0] != '\0') {
        lv_obj_t *button = nk_button(card, cfg->action_text, true);

        if (cfg->on_action != NULL)
            lv_obj_add_event_cb(button, cfg->on_action, LV_EVENT_CLICKED, cfg->user_data);
    }

    return card;
}

// 計測できなかった区間を示す斜線を描く。
static void on_draw_gap_hatch(lv_event_t *e) {
    lv_obj_t *object = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);

    if (object == NULL || layer == NULL)
        return;

    lv_area_t coordinates;
    lv_obj_get_coords(object, &coordinates);

    int32_t width = lv_area_get_width(&coordinates);
    int32_t height = lv_area_get_height(&coordinates);

    if (width <= 2 || height <= 2)
        return;

    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = NK_SERIOUS;
    line.width = 2;
    line.opa = LV_OPA_60;

    const int32_t step = 8;

    for (int32_t offset = -height; offset < width + height; offset += step) {
        int32_t x1 = coordinates.x1 + offset;
        int32_t y1 = coordinates.y2;
        int32_t x2 = coordinates.x1 + offset + height;
        int32_t y2 = coordinates.y1;

        if (x1 < coordinates.x1) {
            int32_t trim = coordinates.x1 - x1;
            x1 = coordinates.x1;
            y1 -= trim;
        }

        if (x2 > coordinates.x2) {
            int32_t trim = x2 - coordinates.x2;
            x2 = coordinates.x2;
            y2 += trim;
        }

        if (y1 >= coordinates.y1 && y2 <= coordinates.y2 && x1 <= coordinates.x2 &&
            x2 >= coordinates.x1) {
            line.p1.x = x1;
            line.p1.y = y1;
            line.p2.x = x2;
            line.p2.y = y2;
            lv_draw_line(layer, &line);
        }
    }
}

// 睡眠段階の概要を帯で描き、欠損区間には斜線を重ねる。
lv_obj_t *nk_hypnogram_band(lv_obj_t *parent, const nk_sleep_record *rec) {
    const int32_t width = NK_CARD_INNER_W;
    lv_obj_t *area = nk_rect(parent, width, 48, NK_CARD, 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);

    lv_obj_t *band = nk_rect(area, width, 28, NK_CARD_2, 4);

    if (rec != NULL) {
        int32_t current = rec->in_bed_from;

        for (int i = 0; i < rec->segment_count; i++) {
            int32_t x0 = current * width / NK_AXIS_MINUTES;
            int32_t x1 = (current + rec->segments[i].minutes) * width / NK_AXIS_MINUTES;

            if (x1 > x0) {
                lv_color_t color = nk_stage_color(rec->segments[i].stage);

                // 取得不足の場合は、浅い睡眠と深い睡眠を区別しない。
                if (rec->quality == NK_QUALITY_INSUFFICIENT &&
                    rec->segments[i].stage != NK_STAGE_WAKE)
                    color = NK_LIGHT;

                lv_obj_t *segment = nk_rect(band, x1 - x0, 28, color, 0);
                lv_obj_set_pos(segment, x0, 0);
            }

            current += rec->segments[i].minutes;
        }

        if (rec->gap_from_min >= 0 && rec->gap_to_min > rec->gap_from_min) {
            int32_t x0 = rec->gap_from_min * width / NK_AXIS_MINUTES;
            int32_t x1 = rec->gap_to_min * width / NK_AXIS_MINUTES;

            if (x1 > x0) {
                lv_obj_t *gap = nk_rect(band, x1 - x0, 28, NK_CARD, 2);
                lv_obj_set_pos(gap, x0, 0);
                lv_obj_set_style_border_width(gap, 1, 0);
                lv_obj_set_style_border_color(gap, NK_SERIOUS, 0);
                lv_obj_add_event_cb(gap, on_draw_gap_hatch, LV_EVENT_DRAW_POST, NULL);
            }
        }
    }

    draw_hour_axis(area, 0, 32, width);
    return area;
}

// 睡眠段階の推移線、イベント印、欠損区間を詳細グラフへ描く。
lv_obj_t *nk_hypnogram_detail(lv_obj_t *parent, const nk_sleep_record *rec) {
    static const char *const levels[] = {"覚醒", "浅い", "深い"};
    const int32_t left = 36;
    const int32_t width = NK_CARD_INNER_W - left;
    const int32_t level_y[] = {24, 58, 92};

    lv_obj_t *area = nk_rect(parent, NK_CARD_INNER_W, 126, NK_CARD, 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);

    for (int i = 0; i < 3; i++) {
        lv_obj_t *label = nk_text(area, levels[i], NK_FS_CAPTION, false, NK_INK_3);
        lv_obj_set_pos(label, 0, level_y[i] - 8);
        lv_obj_set_pos(nk_rect(area, width, 1, NK_CARD_2, 0), left, level_y[i]);
    }

    if (rec != NULL) {
        // イベントが発生した時刻を、小さな丸で示す。
        for (int i = 0; i < rec->marker_count; i++) {
            int32_t x = left + rec->markers[i].minute_from_23 * width / NK_AXIS_MINUTES;
            lv_obj_t *dot =
                nk_rect(area, 8, 8, marker_color(rec->markers[i].type), LV_RADIUS_CIRCLE);
            lv_obj_set_pos(dot, x - 4, 4);
        }

        int32_t current = rec->in_bed_from;
        int point_count = 0;

        for (int i = 0; i < rec->segment_count && point_count + 2 <= 32; i++) {
            int stage = (int)rec->segments[i].stage;

            if (rec->quality == NK_QUALITY_INSUFFICIENT && stage == (int)NK_STAGE_DEEP)
                stage = (int)NK_STAGE_LIGHT;

            int32_t y = level_y[stage];
            s_detail_stage_pts[point_count].x = left + current * width / NK_AXIS_MINUTES;
            s_detail_stage_pts[point_count].y = y;

            current += rec->segments[i].minutes;
            s_detail_stage_pts[point_count + 1].x = left + current * width / NK_AXIS_MINUTES;
            s_detail_stage_pts[point_count + 1].y = y;
            point_count += 2;
        }

        lv_obj_t *line = lv_line_create(area);
        lv_line_set_points(line, s_detail_stage_pts, (uint32_t)point_count);
        lv_obj_set_style_line_width(line, 3, 0);
        lv_obj_set_style_line_color(line, NK_SERIES, 0);

        // 欠損区間には斜線と「計測なし」の表示を重ねる。
        if (rec->gap_from_min >= 0 && rec->gap_to_min > rec->gap_from_min) {
            int32_t x0 = left + rec->gap_from_min * width / NK_AXIS_MINUTES;
            int32_t x1 = left + rec->gap_to_min * width / NK_AXIS_MINUTES;

            if (x1 > x0) {
                lv_obj_t *gap = nk_rect(area, x1 - x0, 76, NK_CARD, 4);
                lv_obj_set_pos(gap, x0, 20);
                lv_obj_set_style_border_width(gap, 1, 0);
                lv_obj_set_style_border_color(gap, NK_SERIOUS, 0);
                lv_obj_add_event_cb(gap, on_draw_gap_hatch, LV_EVENT_DRAW_MAIN_END, NULL);

                lv_obj_t *label = nk_text(gap, "計測なし", NK_FS_CAPTION, true, NK_INK);
                lv_obj_set_style_bg_color(label, NK_CARD, 0);
                lv_obj_set_style_bg_opa(label, LV_OPA_90, 0);
                lv_obj_set_style_pad_hor(label, 4, 0);
                lv_obj_set_style_pad_ver(label, 2, 0);
                lv_obj_set_style_radius(label, 4, 0);
                lv_obj_center(label);
            }
        }
    }

    draw_hour_axis(area, left, 108, width);
    return area;
}

// 最大7日分の就寝・起床時刻を、曜日ごとの帯で描く。
lv_obj_t *nk_rhythm(lv_obj_t *parent, const nk_sleep_record *const *week_days, int day_count) {
    static const char *const weekdays[] = {"月", "火", "水", "木", "金", "土", "日"};
    const int32_t left = 36;
    const int32_t width = NK_CARD_INNER_W - left;
    const int32_t height = 84;

    lv_obj_t *area = nk_rect(parent, NK_CARD_INNER_W, height + 22, NK_CARD, 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);

    axis_lbl(area, "21時", 0, 0, -1);
    axis_lbl(area, "3時", 0, height / 2 - 6, -1);
    axis_lbl(area, "9時", 0, height - 12, -1);

    for (int i = 0; i < day_count && i < 7; i++) {
        int32_t center_x = left + (2 * i + 1) * width / 14;
        axis_lbl(area, weekdays[i], center_x, height + 6, 0);

        const nk_sleep_record *rec = week_days != NULL ? week_days[i] : NULL;

        if (rec == NULL || rec->quality == NK_QUALITY_FAILED)
            continue;

        // 21時から翌9時までの720分を、グラフの高さに変換する。
        int32_t y0 = rec->bed_min_from_21 * height / 720;
        int32_t y1 = rec->wake_min_from_21 * height / 720;

        if (y0 < 0)
            y0 = 0;

        if (y1 > height)
            y1 = height;

        if (y1 > y0) {
            lv_obj_t *bar = nk_rect(area, 16, y1 - y0, NK_SERIES, 6);
            lv_obj_set_pos(bar, center_x - 8, y0);

            if (rec->quality == NK_QUALITY_INSUFFICIENT)
                lv_obj_set_style_bg_opa(bar, LV_OPA_50, 0);
        }
    }

    return area;
}

// 最新の記録に対応するアドバイス一覧を開く。
static void on_open_advice_clicked(lv_event_t *e) {
    (void)e;
    nk_open_advice_list_ad01(nk_ui_store_latest());
}

// アドバイス本文と、必要に応じた一覧へのリンクを表示する。
lv_obj_t *nk_advice_card(lv_obj_t *parent, const char *caption, const char *text,
                         bool show_all_link) {
    lv_obj_t *card = nk_card(parent);
    lv_obj_t *head = nk_box(card, LV_FLEX_FLOW_ROW);
    lv_obj_t *label = nk_text(head, caption, NK_FS_SMALL, false, NK_INK_3);
    lv_obj_set_flex_grow(label, 1);

    if (show_all_link) {
        lv_obj_t *link = nk_text(head, "すべて見る >", NK_FS_CAPTION, true, NK_BRAND);
        lv_obj_set_clickable(link, true);
        lv_obj_set_ext_click_area(link, 12);
        lv_obj_add_event_cb(link, on_open_advice_clicked, LV_EVENT_CLICKED, NULL);
    }

    nk_wrap_text(card, text, NK_FS_BODY + 1, true, NK_INK);
    return card;
}

// 閉じるボタンが押されたら、表示中のモーダルを閉じる。
static void on_close_modal_clicked(lv_event_t *e) {
    (void)e;
    nk_modal_close();
}

// 表示中のモーダルを削除し、保持しているポインタを解除する。
void nk_modal_close(void) {
    if (s_modal_root != NULL) {
        lv_obj_delete(s_modal_root);
        s_modal_root = NULL;
    }
}

// モーダルが表示されているかを返す。
bool nk_modal_is_open(void) {
    return s_modal_root != NULL;
}

// 画面を覆うモーダルと、内容を配置するパネルを作る。
static lv_obj_t *create_modal_sheet(const char *title_text) {
    nk_modal_close();

    s_modal_root = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_modal_root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_modal_root, NK_BG, 0);
    lv_obj_set_style_bg_opa(s_modal_root, LV_OPA_90, 0);
    lv_obj_set_style_border_width(s_modal_root, 0, 0);
    lv_obj_set_style_pad_all(s_modal_root, NK_PAGE_PAD, 0);
    lv_obj_set_flex_flow(s_modal_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_modal_root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *panel = nk_card(s_modal_root);
    nk_text(panel, title_text, NK_FS_TITLE, true, NK_INK);
    return panel;
}

// 別ファイルからも使えるモーダルの作成口を提供する。
lv_obj_t *nk_modal_create(const char *title) {
    return create_modal_sheet(title);
}

// 睡眠段階と欠損表示の見方を説明する画面を開く。
void nk_open_help_st03(void) {
    lv_obj_t *panel = create_modal_sheet("睡眠段階とスコアの見方（ST-03）");

    nk_wrap_text(panel,
                 "・深い睡眠：体と脳をしっかり休める時間帯です（推定値）。\n"
                 "・浅い睡眠：眠りの大半を占める標準的な睡眠段階です。\n"
                 "・覚醒：夜中に目が覚めた、または寝返りが多い時間帯です。\n"
                 "・斜線の枠：アプリ停止やセンサー未取得だった区間です。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *button = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 記録数と品質を確認し、アドバイスか記録不足の案内を表示する。
void nk_open_advice_list_ad01(const nk_sleep_record *rec) {
    lv_obj_t *panel = create_modal_sheet("今日のアドバイス一覧（AD-01）");

    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    int ok_count = 0;
    int total = nk_ui_store_count();

    for (int i = 0; i < total; i++) {
        const nk_sleep_record *item = nk_ui_store_get(i);

        if (item != NULL && item->quality == NK_QUALITY_OK)
            ok_count++;
    }

    if (app.debug_state == NK_UX7_NOT_ENOUGH_NIGHTS || ok_count < 3) {
        nk_empty_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.style = NK_EMPTY_INLINE;
        cfg.title = nk_ux7_reason_info(10)->message;
        (void)nk_empty(panel, &cfg);
    } else if (rec != NULL) {
        nk_text(panel, "根拠", NK_FS_CAPTION, false, NK_INK_3);
        nk_wrap_text(panel, rec->advice_basis, NK_FS_BODY, false, NK_INK);

        nk_text(panel, "提案（睡眠習慣）", NK_FS_CAPTION, false, NK_INK_3);
        nk_wrap_text(panel, rec->advice_habit, NK_FS_BODY, false, NK_INK);

        nk_text(panel, "提案（カーテン設定）", NK_FS_CAPTION, false, NK_INK_3);
        nk_wrap_text(panel, rec->advice_curtain, NK_FS_BODY, false, NK_INK);
    } else
        nk_wrap_text(panel, "今夜おやすみを記録すると、翌朝からアドバイスが表示されます。",
                     NK_FS_BODY, false, NK_INK_2);

    lv_obj_t *button = nk_button(panel, "ホームへ戻る", true);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 選択された目覚めの気分を保存し、元の画面を更新する。
static void on_mood_choice_clicked(lv_event_t *e) {
    int mood = (int)(intptr_t)lv_event_get_user_data(e);
    nk_ui_store_set_mood(mood);
    nk_modal_close();
    nk_ui_open(nk_ui_current());
}

// 保存・分析の状態と、目覚めの気分を選ぶ画面を表示する。
void nk_open_morning_summary_nt04(void) {
    lv_obj_t *panel = create_modal_sheet("おはようございます（NT-04）");

    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    if (app.analysis_state == NK_ANALYSIS_RUN_SAVING || app.debug_state == NK_UX7_SAVING) {
        nk_banner_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tone = NK_BANNER_PROGRESS;
        cfg.title = "記録を保存しています";
        (void)nk_banner_create(panel, &cfg);
    } else if (app.analysis_state == NK_ANALYSIS_RUN_ANALYZING ||
               app.debug_state == NK_UX7_ANALYZING) {
        nk_banner_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tone = NK_BANNER_PROGRESS;
        cfg.title = "昨夜の記録を分析しています";
        cfg.body = "前回の結果を表示しています";
        (void)nk_banner_create(panel, &cfg);
    }

    nk_wrap_text(panel, "計測を終えました。今朝の目覚めはいかがですか？（飛ばすこともできます）",
                 NK_FS_BODY, false, NK_INK_2);

    lv_obj_t *row = nk_box(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);

    static const char *const moods[] = {"すっきり", "ふつう", "ねむい"};

    for (int i = 0; i < 3; i++) {
        lv_obj_t *button = nk_button(row, moods[i], false);
        lv_obj_set_flex_grow(button, 1);
        lv_obj_add_event_cb(button, on_mood_choice_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)(i + 1));
    }

    lv_obj_t *button = nk_button(panel, "ホームを見る", true);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 目覚めの気分を後から選ぶ画面を表示する。
void nk_open_mood_picker(void) {
    lv_obj_t *panel = create_modal_sheet("目覚めの気分を記録");

    nk_wrap_text(panel, "今朝の目覚めの気分を選べます（スコアには影響しません）。", NK_FS_SMALL,
                 false, NK_INK_2);

    lv_obj_t *row = nk_box(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 8, 0);

    static const char *const moods[] = {"すっきり", "ふつう", "ねむい"};

    for (int i = 0; i < 3; i++) {
        lv_obj_t *button = nk_button(row, moods[i], false);
        lv_obj_set_flex_grow(button, 1);
        lv_obj_add_event_cb(button, on_mood_choice_clicked, LV_EVENT_CLICKED,
                            (void *)(intptr_t)(i + 1));
    }

    lv_obj_t *button = nk_button(panel, "キャンセル", false);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 選択中の夜の記録を削除し、睡眠記録の画面へ戻る。
static void on_confirm_delete_clicked(lv_event_t *e) {
    (void)e;
    nk_ui_store_delete_selected();
    nk_modal_close();
    nk_ui_open(NK_UI_RECORD_DAY);
}

// 選択中の夜の記録を削除する前に、確認画面を表示する。
void nk_open_delete_confirm(void) {
    lv_obj_t *panel = create_modal_sheet("この夜の記録を削除しますか？");

    nk_wrap_text(panel,
                 "削除すると元に戻せません。この夜の睡眠スコアと詳細データが消去"
                 "されます。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *delete_button = nk_button(panel, "削除する", true);
    lv_obj_add_event_cb(delete_button, on_confirm_delete_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *cancel_button = nk_button(panel, "キャンセル", false);
    lv_obj_add_event_cb(cancel_button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 保存済みの記録をすべて削除し、ホームへ戻る。
static void on_delete_all_records_clicked(lv_event_t *e) {
    (void)e;

    while (nk_ui_store_count() > 0)
        nk_ui_store_delete_selected();

    nk_modal_close();
    nk_ui_open(NK_UI_HOME);
}

// マイクの許可を依頼し、モーダルを閉じて画面を更新する。
static void on_modal_grant_mic(lv_event_t *e) {
    (void)e;
    nk_app_state_request_mic_permission();
    nk_modal_close();
    nk_ui_refresh();
}

// 登録されたデータ管理画面を優先し、未登録なら共通の説明画面を開く。
void nk_open_privacy_modal(void) {
    if (nk_dispatch_data_action())
        return;

    lv_obj_t *panel = create_modal_sheet("データとプライバシー（ST-02）");

    nk_app_state_snapshot app;
    nk_app_state_get(&app);

    if (!app.perm_mic || app.debug_state == NK_UX7_PERM_MIC) {
        nk_notice_row_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tone = NK_BANNER_WARN;
        cfg.title = "マイクがオフのため、いびきは記録されません";
        cfg.action_text = "マイクを許可";
        cfg.on_action = on_modal_grant_mic;
        (void)nk_notice_row(panel, &cfg);
    }

    nk_wrap_text(panel,
                 "・生の音声は端末内で解析後すぐに破棄され、外部へ送信されません。\n"
                 "・保存された睡眠記録はいつでも削除できます。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *delete_button = nk_button(panel, "すべての記録を削除する", false);
    lv_obj_add_event_cb(delete_button, on_delete_all_records_clicked, LV_EVENT_CLICKED, NULL);

    lv_obj_t *close_button = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(close_button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 利用しているライブラリのライセンスを表示する。
void nk_open_license_modal(void) {
    lv_obj_t *panel = create_modal_sheet("ライセンス表示（ST-04）");

    nk_wrap_text(panel,
                 "・LVGL (MIT License)\n"
                 "・SDL3 (zlib License)\n"
                 "・SQLite / SQLCipher (Public Domain / BSD-3-Clause)\n"
                 "・Noto Sans JP (SIL Open Font License 1.1)",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *button = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 電池の最適化に関するAndroidの設定画面を開く。
static void on_open_battery_opt_settings(lv_event_t *e) {
    (void)e;
    nk_app_state_open_system_settings("battery_optimization");
    nk_modal_close();
}

// 計測できなかった理由と、次に行う操作を表示する。
void nk_open_gap_reasons_modal(const nk_sleep_record *rec) {
    lv_obj_t *panel = create_modal_sheet("計測できなかった時間の理由");

    unsigned int reasons = (rec != NULL && rec->reasons != 0) ? rec->reasons : NK_ANALYSIS_Q04;
    bool service_killed = rec != NULL ? rec->end_service_killed : true;

    // mainの表示順に合わせ、Q04・Q08の後にQ09を表示する。
    if ((reasons & NK_ANALYSIS_Q04) != 0 || reasons == 0) {
        char message[128];
        nk_ux7_format_q04("3:10", "4:40", service_killed, message, sizeof(message));

        const nk_ai2_reason_info *reason = nk_ux7_reason_info(4);
        nk_notice_row_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = message;
        cfg.body = "アプリが途中で止まると、その間は記録されません";
        cfg.action_text = reason->next_text;
        cfg.on_action = on_open_battery_opt_settings;
        (void)nk_notice_row(panel, &cfg);
    }

    if ((reasons & NK_ANALYSIS_Q08) != 0) {
        const nk_ai2_reason_info *reason = nk_ux7_reason_info(8);
        nk_notice_row_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tone = NK_BANNER_WARN;
        cfg.title = reason->message;
        cfg.body = "この時間帯はいびき・呼吸音を記録していません";
        (void)nk_notice_row(panel, &cfg);
    }

    if ((reasons & NK_ANALYSIS_Q09) != 0) {
        const nk_ai2_reason_info *reason = nk_ux7_reason_info(9);
        nk_notice_row_config cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = reason->message;
        cfg.body = reason->next_text;
        (void)nk_notice_row(panel, &cfg);
    }

    lv_obj_t *button = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// スマホの置き方と試し計測の目安を表示する。
void nk_open_placement_check_modal(void) {
    lv_obj_t *panel = create_modal_sheet("置き方を確かめる（試し計測）");

    nk_wrap_text(panel,
                 "スマホを枕元のマットレスの上に、画面を上にして置いてください。\n"
                 "充電ケーブルをつなぐと、朝まで安定して記録できます。",
                 NK_FS_SMALL + 1, false, NK_INK_2);

    nk_banner_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.tone = NK_BANNER_INFO;
    cfg.title = "置き方は大丈夫です";
    cfg.body = "（AI-2 4 章：10 秒間の試し計測の目安）";
    (void)nk_banner_create(panel, &cfg);

    lv_obj_t *button = nk_button(panel, "閉じる", true);
    lv_obj_add_event_cb(button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}

// 説明用モーダルを閉じ、カーテンの接続画面へ移動する。
static void on_open_curtain_from_modal(lv_event_t *e) {
    (void)e;
    nk_modal_close();
    nk_ui_open(NK_UI_CURTAIN_CONNECT);
}

// 自動モードの一時停止を解除し、画面を更新する。
static void on_resume_automode_from_modal(lv_event_t *e) {
    (void)e;
    nk_app_state_set_auto_paused(false, NULL);

    if (nk_app_state_get_debug_state() == NK_UX7_AUTO_PAUSED)
        nk_app_state_set_debug_state(NK_UX7_NONE);

    nk_modal_close();
    nk_ui_refresh();
}

// 自動モードが一時停止した理由と、復旧の手順を表示する。
void nk_open_auto_pause_guide_modal(const char *reason) {
    lv_obj_t *panel = create_modal_sheet("自動モード一時停止の直し方");

    char message[160];
    (void)snprintf(message, sizeof(message), "理由：%s",
                   (reason != NULL && reason[0] != '\0') ? reason : "カーテンにつながりません");

    nk_wrap_text(panel, message, NK_FS_BODY, true, NK_SERIOUS);
    nk_wrap_text(panel,
                 "1. ハブの電源とインターネット接続を確かめます。\n"
                 "2. カーテンとの接続設定（トークン・シークレット）を確認します。\n"
                 "3. 正確なアラームの許可がオンになっているか確認します。",
                 NK_FS_SMALL, false, NK_INK_2);

    lv_obj_t *connect_button = nk_button(panel, "接続を確かめる", true);
    lv_obj_add_event_cb(connect_button, on_open_curtain_from_modal, LV_EVENT_CLICKED, NULL);

    lv_obj_t *resume_button = nk_button(panel, "一時停止を解除する", false);
    lv_obj_add_event_cb(resume_button, on_resume_automode_from_modal, LV_EVENT_CLICKED, NULL);

    lv_obj_t *close_button = nk_button(panel, "閉じる", false);
    lv_obj_add_event_cb(close_button, on_close_modal_clicked, LV_EVENT_CLICKED, NULL);
}
