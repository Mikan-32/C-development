/*
 * 画面の土台：下部タブ、画面の切り替え、画面どうしで共有する部品
 */
#include "automode.h"
#include "curtain.h"
#include "nk_app_state.h"
#include "nk_events.h"
#include "nk_ux7.h"
#include "nk_widgets.h"
#include "ui_internal.h"

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define TAB_COUNT 4
#define TAB_H     64

static const char *const k_tab_names[TAB_COUNT] = {"ホーム", "睡眠記録", "睡眠モード", "設定"};
static const nk_ui_screen k_tab_screens[TAB_COUNT] = {NK_UI_HOME, NK_UI_RECORD_DAY, NK_UI_NIGHT,
                                                      NK_UI_SETTINGS};

static struct {
    lv_obj_t *root;
    lv_obj_t *page; /* タブの上の、スクロールする部分 */
    lv_obj_t *tabbar;
    lv_obj_t *tab_labels[TAB_COUNT];
    lv_obj_t *tab_marks[TAB_COUNT];
    nk_ui_screen current;
} s_ui;

static int32_t s_safe_top = 0;
static int32_t s_safe_bottom = 0;
static int32_t s_safe_left = 0;
static int32_t s_safe_right = 0;
static nk_ui_text_input_cb s_text_input_cb = NULL;
static void *s_text_input_ud = NULL;
static bool s_text_input_active = false;

static void apply_safe_insets(void) {
    if (s_ui.root != NULL) {
        bool hide_bar = (s_ui.current == NK_UI_TRACKING);
        lv_obj_set_style_pad_top(s_ui.root, s_safe_top, 0);
        lv_obj_set_style_pad_left(s_ui.root, s_safe_left, 0);
        lv_obj_set_style_pad_right(s_ui.root, s_safe_right, 0);
        lv_obj_set_style_pad_bottom(s_ui.root, hide_bar ? s_safe_bottom : 0, 0);
    }
    if (s_ui.tabbar != NULL) {
        lv_obj_set_height(s_ui.tabbar, nk_px(TAB_H) + s_safe_bottom);
        lv_obj_set_style_pad_bottom(s_ui.tabbar, s_safe_bottom, 0);
    }
}

void nk_ui_set_safe_insets(int32_t top_px, int32_t bottom_px, int32_t left_px, int32_t right_px) {
    s_safe_top = top_px > 0 ? top_px : 0;
    s_safe_bottom = bottom_px > 0 ? bottom_px : 0;
    s_safe_left = left_px > 0 ? left_px : 0;
    s_safe_right = right_px > 0 ? right_px : 0;
    apply_safe_insets();
}

void nk_ui_get_safe_insets(int32_t *top_px, int32_t *bottom_px, int32_t *left_px,
                           int32_t *right_px) {
    if (top_px != NULL) {
        *top_px = s_safe_top;
    }
    if (bottom_px != NULL) {
        *bottom_px = s_safe_bottom;
    }
    if (left_px != NULL) {
        *left_px = s_safe_left;
    }
    if (right_px != NULL) {
        *right_px = s_safe_right;
    }
}

void nk_ui_set_text_input_handler(nk_ui_text_input_cb cb, void *userdata) {
    s_text_input_cb = cb;
    s_text_input_ud = userdata;
    s_text_input_active = false;
}

void nk_ui_notify_text_input(bool active) {
    if (s_text_input_active == active && !active) {
        return;
    }
    s_text_input_active = active;
    if (s_text_input_cb != NULL) {
        s_text_input_cb(active, s_text_input_ud);
    }
}

int32_t nk_card_inner_w(void) {
    lv_display_t *disp = lv_display_get_default();
    int32_t hor = disp != NULL ? lv_display_get_horizontal_resolution(disp) : nk_px(NK_SCREEN_W);
    int32_t inner =
        hor - s_safe_left - s_safe_right - 2 * nk_px(NK_PAGE_PAD) - 2 * nk_px(NK_CARD_PAD);
    return inner > nk_px(160) ? inner : nk_px(NK_CARD_INNER_W);
}

/* 寝床に入った 23:20 から順に。合計 7 時間 32 分（覚醒 54 分、深い眠り 72 分） */
const nk_segment nk_demo_segments[] = {
    {NK_STAGE_WAKE, 28}, {NK_STAGE_LIGHT, 20}, {NK_STAGE_DEEP, 40}, {NK_STAGE_LIGHT, 40},
    {NK_STAGE_WAKE, 6},  {NK_STAGE_LIGHT, 30}, {NK_STAGE_DEEP, 22}, {NK_STAGE_LIGHT, 100},
    {NK_STAGE_WAKE, 16}, {NK_STAGE_LIGHT, 70}, {NK_STAGE_DEEP, 10}, {NK_STAGE_LIGHT, 66},
    {NK_STAGE_WAKE, 4},
};
const int nk_demo_segment_count = (int)(sizeof(nk_demo_segments) / sizeof(nk_demo_segments[0]));

lv_color_t nk_stage_color(nk_stage stage) {
    switch (stage) {
    case NK_STAGE_WAKE:
        return NK_WAKE;
    case NK_STAGE_DEEP:
        return NK_DEEP;
    default:
        return NK_LIGHT;
    }
}

/* ---------------------------------------------------------------- 画面の切り替え */

static int tab_of(nk_ui_screen screen) {
    switch (screen) {
    case NK_UI_HOME:
        return 0;
    case NK_UI_NIGHT:
    case NK_UI_TRACKING:
    case NK_UI_ALARM_SETTINGS:
        return 2;
    case NK_UI_SETTINGS:
    case NK_UI_BEDROOM:
    case NK_UI_CURTAIN_CONNECT:
    case NK_UI_AUTOMODE_SETUP:
    case NK_UI_DEBUG:
        return 3;
    default:
        return 1;
    }
}

static void update_tabs(void) {
    int active = tab_of(s_ui.current);
    bool hide_bar = (s_ui.current == NK_UI_TRACKING);
    if (s_ui.tabbar != NULL) {
        lv_obj_set_hidden(s_ui.tabbar, hide_bar);
    }
    if (s_ui.root != NULL) {
        lv_obj_set_style_bg_color(s_ui.root, hide_bar ? NK_NIGHT : NK_BG, 0);
    }
    apply_safe_insets();
    for (int i = 0; i < TAB_COUNT; i++) {
        bool on = i == active;
        lv_obj_set_hidden(s_ui.tab_marks[i], !on);
        lv_obj_set_style_text_font(s_ui.tab_labels[i], nk_font(NK_FS_SMALL + 1, on), 0);
        lv_obj_set_style_text_color(s_ui.tab_labels[i], on ? NK_BRAND : NK_INK_3, 0);
    }
}

static void build_screen(nk_ui_screen screen, int32_t scroll_y) {
    static void (*const k_build[NK_UI_SCREEN_COUNT])(lv_obj_t *) = {
        nk_build_home,    nk_build_record_day,      nk_build_record_week,    nk_build_record_detail,
        nk_build_night,   nk_build_tracking,        nk_build_alarm_settings, nk_build_settings,
        nk_build_bedroom, nk_build_curtain_connect, nk_build_automode_setup, nk_build_debug,
    };
    if ((int)screen < 0 || (int)screen >= (int)NK_UI_SCREEN_COUNT || s_ui.page == NULL) {
        return;
    }
    s_ui.current = screen;
    lv_obj_clean(s_ui.page);
    k_build[screen](s_ui.page);
    lv_obj_scroll_to_y(s_ui.page, scroll_y, LV_ANIM_OFF);
    update_tabs();
}

void nk_ui_open(nk_ui_screen screen) {
    if ((int)screen < 0 || (int)screen >= (int)NK_UI_SCREEN_COUNT || s_ui.page == NULL) {
        return;
    }
    nk_ui_notify_text_input(false);
    nk_modal_close();
    build_screen(screen, 0);
}

void nk_ui_refresh(void) {
    if (s_ui.page == NULL) {
        return;
    }
    int32_t y = lv_obj_get_scroll_y(s_ui.page);
    if (y < 0) {
        y = 0;
    }
    build_screen(s_ui.current, y);
}

void nk_ui_reload_store(void) {
    nk_ui_store_init();
}

bool nk_ui_handle_sdl_event(const void *sdl_event) {
    if (sdl_event == NULL) {
        return false;
    }
    nk_event_kind kind = NK_EVENT_STATE_NONE;
    int32_t code = 0;
    intptr_t data = 0;
    if (!nk_events_decode((const SDL_Event *)sdl_event, &kind, &code, &data)) {
        return false;
    }
    (void)code;
    (void)data;
    if (s_ui.page != NULL) {
        nk_ui_refresh();
    }
    return true;
}

nk_ui_screen nk_ui_current(void) {
    return s_ui.current;
}

bool nk_ui_back(void) {
    nk_ui_notify_text_input(false);
    if (nk_settings_close_modals()) {
        return true;
    }
    if (nk_modal_is_open()) {
        nk_modal_close();
        return true;
    }
    if (s_ui.current == NK_UI_TRACKING) {
        /* UX-2 4 章：計測中は誤って止めないため、戻るボタンでは閉じない */
        return false;
    }
    if (s_ui.current == NK_UI_RECORD_DETAIL) {
        nk_ui_open(NK_UI_RECORD_DAY);
        return true;
    }
    if (s_ui.current == NK_UI_ALARM_SETTINGS) {
        nk_ui_open(NK_UI_NIGHT);
        return true;
    }
    if (s_ui.current == NK_UI_CURTAIN_CONNECT || s_ui.current == NK_UI_AUTOMODE_SETUP) {
        nk_ui_open(NK_UI_BEDROOM);
        return true;
    }
    if (s_ui.current == NK_UI_BEDROOM || s_ui.current == NK_UI_DEBUG) {
        nk_ui_open(NK_UI_SETTINGS);
        return true;
    }
    return false;
}

void nk_ui_scroll_by(int32_t dy) {
    if (s_ui.page != NULL) {
        lv_obj_scroll_by_bounded(s_ui.page, 0, dy, LV_ANIM_OFF);
    }
}

/* 押された部品の中で画面を作り直さないよう、切り替えは次の周回で行う */
static void open_later(void *screen) {
    nk_ui_open((nk_ui_screen)(intptr_t)screen);
}

static void back_later(void *unused) {
    (void)unused;
    (void)nk_ui_back();
}

static void on_open_clicked(lv_event_t *e) {
    (void)lv_async_call(open_later, lv_event_get_user_data(e));
}

static void on_back_clicked(lv_event_t *e) {
    (void)e;
    (void)lv_async_call(back_later, NULL);
}

void nk_on_click_open(lv_obj_t *obj, nk_ui_screen screen) {
    lv_obj_set_clickable(obj, true);
    lv_obj_add_event_cb(obj, on_open_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)screen);
}

static void build_tabbar(lv_obj_t *root) {
    lv_obj_t *bar = nk_box(root, LV_FLEX_FLOW_ROW);
    s_ui.tabbar = bar;
    lv_obj_set_height(bar, nk_px(TAB_H) + s_safe_bottom);
    lv_obj_set_style_pad_column(bar, 0, 0);
    lv_obj_set_style_pad_bottom(bar, s_safe_bottom, 0);
    lv_obj_set_style_bg_color(bar, NK_TABBAR, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bar, nk_px(1), 0);
    lv_obj_set_style_border_color(bar, NK_CARD_2, 0);
    for (int i = 0; i < TAB_COUNT; i++) {
        lv_obj_t *tab = nk_rect(bar, 0, LV_PCT(100), NK_TABBAR, 0);
        lv_obj_set_style_bg_opa(tab, LV_OPA_TRANSP, 0);
        lv_obj_set_flex_grow(tab, 1);
        nk_on_click_open(tab, k_tab_screens[i]);
        s_ui.tab_marks[i] = nk_rect(tab, nk_px(48), nk_px(3), NK_BRAND, nk_px(2));
        lv_obj_align(s_ui.tab_marks[i], LV_ALIGN_TOP_MID, 0, 0);
        s_ui.tab_labels[i] = nk_text(tab, k_tab_names[i], NK_FS_SMALL + 1, false, NK_INK_3);
        lv_obj_center(s_ui.tab_labels[i]);
    }
}

void nk_ui_init(void) {
    memset(&s_ui, 0, sizeof(s_ui));
    (void)nk_events_init();
    nk_app_state_init();
    lv_obj_t *root = lv_screen_active();
    s_ui.root = root;
    lv_obj_remove_style_all(root);
    lv_obj_set_style_bg_color(root, NK_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollable(root, false);

    s_ui.page = lv_obj_create(root);
    lv_obj_remove_style_all(s_ui.page);
    lv_obj_set_width(s_ui.page, LV_PCT(100));
    lv_obj_set_flex_grow(s_ui.page, 1);
    lv_obj_set_flex_flow(s_ui.page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(s_ui.page, nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_style_pad_top(s_ui.page, nk_px(20), 0);
    lv_obj_set_style_pad_bottom(s_ui.page, nk_px(24), 0);
    lv_obj_set_style_pad_row(s_ui.page, nk_px(12), 0);
    lv_obj_set_scroll_dir(s_ui.page, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_ui.page, LV_SCROLLBAR_MODE_OFF);

    build_tabbar(root);
    apply_safe_insets();
    nk_ui_open(NK_UI_HOME);
}

void nk_ui_deinit(void) {
    nk_ui_notify_text_input(false);
    nk_modal_close();
    if (s_ui.page != NULL) {
        lv_obj_clean(lv_screen_active());
    }
    nk_app_state_deinit();
    nk_automode_deinit();
    nk_curtain_deinit();
    memset(&s_ui, 0, sizeof(s_ui));
}

/* ---------------------------------------------------------------- 部品 */

lv_obj_t *nk_box(lv_obj_t *parent, lv_flex_flow_t flow) {
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, flow);
    lv_obj_set_clickable(box, false);
    lv_obj_set_scrollable(box, false);
    if (flow == LV_FLEX_FLOW_COLUMN) {
        lv_obj_set_style_pad_row(box, nk_px(4), 0);
    } else {
        lv_obj_set_flex_align(box, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(box, nk_px(8), 0);
    }
    return box;
}

lv_obj_t *nk_rect(lv_obj_t *parent, int32_t w, int32_t h, lv_color_t color, int32_t radius) {
    lv_obj_t *rect = lv_obj_create(parent);
    lv_obj_remove_style_all(rect);
    lv_obj_set_size(rect, w, h);
    lv_obj_set_style_bg_color(rect, color, 0);
    lv_obj_set_style_bg_opa(rect, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rect, radius, 0);
    lv_obj_set_clickable(rect, false);
    lv_obj_set_scrollable(rect, false);
    return rect;
}

lv_obj_t *nk_card(lv_obj_t *parent) {
    lv_obj_t *card = nk_box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(card, NK_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, nk_px(16), 0);
    lv_obj_set_style_pad_all(card, nk_px(NK_CARD_PAD), 0);
    lv_obj_set_style_pad_row(card, nk_px(8), 0);
    return card;
}

lv_obj_t *nk_text(lv_obj_t *parent, const char *text, int32_t px, bool bold, lv_color_t color) {
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, nk_font(px, bold), 0);
    lv_obj_set_style_text_color(label, color, 0);
    return label;
}

lv_obj_t *nk_wrap_text(lv_obj_t *parent, const char *text, int32_t px, bool bold,
                       lv_color_t color) {
    lv_obj_t *label = nk_text(parent, text, px, bold, color);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(label, LV_PCT(100));
    lv_obj_set_style_text_line_space(label, nk_px(4), 0);
    return label;
}

lv_obj_t *nk_card_title(lv_obj_t *card, const char *title, const char *note) {
    lv_obj_t *row = nk_box(card, LV_FLEX_FLOW_ROW);
    nk_text(row, title, NK_FS_TITLE, true, NK_INK);
    if (note != NULL) {
        nk_text(row, note, NK_FS_CAPTION, false, NK_INK_3);
    }
    return row;
}

lv_obj_t *nk_button(lv_obj_t *parent, const char *text, bool primary) {
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button, LV_PCT(100), nk_px(48));
    lv_obj_set_style_radius(button, nk_px(14), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(button, primary ? NK_BRAND : NK_CARD, 0);
    lv_obj_set_style_bg_color(button, primary ? NK_INK : NK_SELECT, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, primary ? 0 : nk_px(2), 0);
    lv_obj_set_style_border_color(button, NK_INK_2, 0);
    lv_obj_t *label = nk_text(button, text, NK_FS_BODY + 1, true, primary ? NK_BRAND_INK : NK_INK);
    lv_obj_center(label);
    return button;
}

lv_obj_t *nk_pill(lv_obj_t *parent, const char *text, lv_color_t color, bool dot) {
    lv_obj_t *pill = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(pill, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(pill, nk_px(12), 0);
    lv_obj_set_style_pad_ver(pill, nk_px(4), 0);
    lv_obj_set_style_pad_column(pill, nk_px(6), 0);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(pill, nk_px(1), 0);
    lv_obj_set_style_border_color(pill, color, 0);
    lv_obj_set_style_bg_color(pill, color, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_20, 0);
    if (dot) {
        nk_rect(pill, nk_px(8), nk_px(8), color, LV_RADIUS_CIRCLE);
    }
    nk_text(pill, text, NK_FS_SMALL, true, color);
    return pill;
}

lv_obj_t *nk_chip(lv_obj_t *parent, const char *text, bool selected) {
    lv_obj_t *chip = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(chip, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(chip, nk_px(14), 0);
    lv_obj_set_style_pad_ver(chip, nk_px(8), 0);
    lv_obj_set_style_radius(chip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(chip, selected ? NK_SELECT : NK_CARD_2, 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chip, selected ? nk_px(2) : 0, 0);
    lv_obj_set_style_border_color(chip, NK_BRAND, 0);
    nk_text(chip, text, NK_FS_SMALL + 1, selected, selected ? NK_INK : NK_INK_2);
    return chip;
}

lv_obj_t *nk_stat(lv_obj_t *parent, const char *caption, const char *value, bool center) {
    lv_obj_t *cell = nk_box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(cell, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_row(cell, nk_px(2), 0);
    lv_obj_set_flex_align(cell, LV_FLEX_ALIGN_START,
                          center ? LV_FLEX_ALIGN_CENTER : LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    nk_text(cell, caption, NK_FS_SMALL, false, NK_INK_3);
    nk_text(cell, value, NK_FS_TITLE, true, NK_INK);
    return cell;
}

lv_obj_t *nk_ring_styled(lv_obj_t *parent, int32_t size, int32_t score, bool reference_only) {
    lv_obj_t *arc = lv_arc_create(parent);
    int32_t s_px = nk_px(size);
    lv_obj_set_size(arc, s_px, s_px);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, score);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_set_clickable(arc, false);
    lv_obj_set_style_pad_all(arc, 0, 0);
    lv_obj_set_style_arc_width(arc, nk_px(10), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, nk_px(10), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, NK_CARD_2, LV_PART_MAIN);
    lv_color_t arc_col =
        reference_only ? NK_INK_3 : (score >= 70 ? NK_GOOD : (score >= 55 ? NK_WARN : NK_SERIOUS));
    lv_obj_set_style_arc_color(arc, arc_col, LV_PART_INDICATOR);
    char text[8];
    lv_snprintf(text, sizeof(text), "%d", (int)score);
    lv_obj_center(nk_text(arc, text, size / 3, true, reference_only ? NK_INK_2 : NK_INK));
    return arc;
}

lv_obj_t *nk_ring(lv_obj_t *parent, int32_t size, int32_t score) {
    return nk_ring_styled(parent, size, score, false);
}

lv_obj_t *nk_switch(lv_obj_t *parent, bool on) {
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_size(sw, nk_px(52), nk_px(30));
    lv_obj_set_style_bg_color(sw, NK_CARD_2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, NK_GOOD, NK_SEL(LV_PART_INDICATOR, LV_STATE_CHECKED));
    lv_obj_set_style_bg_color(sw, NK_INK, LV_PART_KNOB);
    lv_obj_set_checked(sw, on);
    return sw;
}

lv_obj_t *nk_pager(lv_obj_t *parent, const char *text) {
    lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_bg_color(row, NK_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, nk_px(12), 0);
    lv_obj_set_style_pad_hor(row, nk_px(16), 0);
    lv_obj_set_style_pad_ver(row, nk_px(10), 0);
    nk_text(row, "‹", NK_FS_TITLE + 3, false, NK_INK_2);
    nk_text(row, text, NK_FS_BODY, true, NK_INK);
    /* 試作の日付がいちばん新しい日なので、未来へは進めない */
    lv_obj_set_style_text_opa(nk_text(row, "›", NK_FS_TITLE + 3, false, NK_INK_3), LV_OPA_40, 0);
    return row;
}

void nk_header(lv_obj_t *parent, const char *back, const char *title) {
    lv_obj_t *bar = nk_rect(parent, LV_PCT(100), nk_px(40), NK_BG, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);
    lv_obj_center(nk_text(bar, title, NK_FS_TITLE + 2, true, NK_INK));
    char text[64];
    lv_snprintf(text, sizeof(text), "‹ %s", back);
    lv_obj_t *back_link = nk_text(bar, text, NK_FS_BODY, false, NK_INK_2);
    lv_obj_align(back_link, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_clickable(back_link, true);
    lv_obj_set_ext_click_area(back_link, nk_px(12));
    lv_obj_add_event_cb(back_link, on_back_clicked, LV_EVENT_CLICKED, NULL);
}

void nk_record_toggle(lv_obj_t *parent, bool week) {
    lv_obj_t *row = nk_box(parent, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_bg_color(row, NK_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_all(row, nk_px(4), 0);
    lv_obj_set_style_pad_column(row, nk_px(4), 0);
    for (int i = 0; i < 2; i++) {
        bool selected = (i == 1) == week;
        lv_obj_t *half =
            nk_rect(row, 0, nk_px(36), selected ? NK_SELECT : NK_CARD, LV_RADIUS_CIRCLE);
        lv_obj_set_flex_grow(half, 1);
        lv_obj_set_style_border_width(half, selected ? nk_px(2) : 0, 0);
        lv_obj_set_style_border_color(half, NK_SERIES, 0);
        lv_obj_center(nk_text(half, i == 0 ? "日" : "週", NK_FS_BODY, selected,
                              selected ? NK_INK : NK_INK_2));
        if (!selected) {
            nk_on_click_open(half, i == 0 ? NK_UI_RECORD_DAY : NK_UI_RECORD_WEEK);
        }
    }
}

/* ---------------------------------------------------------------- UX-7 共通トップバナー */

static void on_banner_retry_analysis(lv_event_t *e) {
    (void)e;
    nk_app_state_retry_analysis_async();
    nk_ui_refresh();
}

static void on_banner_resume_tracking(lv_event_t *e) {
    (void)e;
    nk_app_state_resume_tracking();
    nk_ui_open(NK_UI_TRACKING);
}

static void on_banner_open_placement(lv_event_t *e) {
    (void)e;
    nk_open_placement_check_modal();
}

static void on_banner_open_exact_alarm(lv_event_t *e) {
    (void)e;
    nk_app_state_open_system_settings("exact_alarm");
    nk_ui_refresh();
}

static void on_banner_open_auto_pause_guide(lv_event_t *e) {
    (void)e;
    nk_app_state_snapshot app;
    nk_app_state_get(&app);
    nk_open_auto_pause_guide_modal(app.auto_pause_reason);
}

void nk_ui_render_top_banner(lv_obj_t *page, nk_ui_screen screen) {
    nk_ux7_state_id st = nk_app_state_select_banner(screen);
    if (st == NK_UX7_NONE) {
        return;
    }

    nk_app_state_snapshot app;
    nk_app_state_get(&app);
    const nk_sleep_record *rec =
        (screen == NK_UI_RECORD_DETAIL) ? nk_ui_store_selected() : nk_ui_store_latest();
    unsigned int rbits = (rec != NULL) ? rec->reasons : 0U;
    if (app.debug_ai2_q >= 1 && app.debug_ai2_q <= 11) {
        rbits = (1U << (unsigned int)app.debug_ai2_q);
    }

    nk_banner_config cfg;
    memset(&cfg, 0, sizeof(cfg));

    char auto_body[128];

    switch (st) {
    case NK_UX7_SAVING:
        cfg.tone = NK_BANNER_PROGRESS;
        cfg.title = "記録を保存しています";
        break;
    case NK_UX7_ANALYZING:
        cfg.tone = NK_BANNER_PROGRESS;
        cfg.title = "昨夜の記録を分析しています";
        cfg.body = "前回の結果を表示しています";
        break;
    case NK_UX7_ANALYSIS_FAILED: {
        const nk_ai2_reason_info *r11 = nk_ux7_reason_info(11);
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = "分析を完了できませんでした";
        cfg.body = "データは保存されています";
        cfg.action_text = r11->next_text;
        cfg.action_is_button = r11->action_is_button;
        cfg.on_action = on_banner_retry_analysis;
        break;
    }
    case NK_UX7_FAILED: {
        int q = (app.debug_ai2_q == 2 || app.debug_ai2_q == 3)
                    ? app.debug_ai2_q
                    : (app.debug_state == NK_UX7_FAILED && rbits == 0
                           ? 2
                           : nk_ux7_pick_primary_reason(NK_UX7_FAILED, rbits));
        const nk_ai2_reason_info *ri = nk_ux7_reason_info(q);
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = ri->message;
        cfg.action_text = ri->next_text;
        cfg.action_is_button = ri->action_is_button;
        break;
    }
    case NK_UX7_INSUFFICIENT: {
        int q = (app.debug_ai2_q >= 5 && app.debug_ai2_q <= 7)
                    ? app.debug_ai2_q
                    : nk_ux7_pick_primary_reason(NK_UX7_INSUFFICIENT, rbits);
        const nk_ai2_reason_info *ri = nk_ux7_reason_info(q);
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = ri->message;
        cfg.body = (ri->detail != NULL && ri->detail[0] != '\0') ? ri->detail : NULL;
        cfg.action_text = ri->next_text;
        cfg.action_is_button = ri->action_is_button;
        if (q == 7) {
            cfg.on_action = on_banner_open_placement;
        }
        break;
    }
    case NK_UX7_TRACKING_INTERRUPTED:
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = "計測が止まっています";
        cfg.body = "（アプリが停止しました）";
        cfg.action_text = "計測を再開する";
        cfg.action_is_button = true;
        cfg.on_action = on_banner_resume_tracking;
        break;
    case NK_UX7_PERM_EXACT_ALARM:
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = "正確な時刻に鳴らすための許可がオフです";
        cfg.body = "アラームと自動モードが使えません";
        cfg.action_text = "設定を開く";
        cfg.action_is_button = true;
        cfg.on_action = on_banner_open_exact_alarm;
        break;
    case NK_UX7_AUTO_PAUSED:
        cfg.tone = NK_BANNER_SERIOUS;
        cfg.title = "自動モードを一時停止しています";
        (void)snprintf(auto_body, sizeof(auto_body), "理由：%s", app.auto_pause_reason);
        cfg.body = auto_body;
        cfg.action_text = "直し方を見る";
        cfg.action_is_button = true;
        cfg.on_action = on_banner_open_auto_pause_guide;
        break;
    default:
        return;
    }

    (void)nk_banner_create(page, &cfg);
}
