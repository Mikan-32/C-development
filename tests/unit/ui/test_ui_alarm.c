#include "nk_theme.h"
#include "nk_widgets.h"
#include "ui.h"
#include "ui_alarm.h"
#include "unity.h"

#include <string.h>

#define TEST_WIDTH  390
#define TEST_HEIGHT 844

static uint32_t s_framebuffer[TEST_WIDTH * TEST_HEIGHT];
static lv_display_t *s_display;

void setUp(void);
void tearDown(void);

/* ウィンドウを使わず、LVGLに描画完了を知らせる。 */
static void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

/* 各テストで設定と文字サイズを戻し、既存の睡眠モード画面を開く。 */
void setUp(void) {
    nk_modal_close();
    nk_ui_alarm_reset_settings();
    nk_theme_set_font_scale(NK_FONT_SCALE_100);
    nk_ui_open(NK_UI_NIGHT);
}

/* 開いている設定画面を閉じ、次のテストに入力部品を残さない。 */
void tearDown(void) {
    nk_modal_close();
    nk_theme_set_font_scale(NK_FONT_SCALE_100);
}

/* 指定した文面のラベルを、子孫の部品から探す。 */
static lv_obj_t *find_label(lv_obj_t *parent, const char *text) {
    if (lv_obj_check_type(parent, &lv_label_class) && strcmp(lv_label_get_text(parent), text) == 0)
        return parent;
    uint32_t count = lv_obj_get_child_count(parent);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *found = find_label(lv_obj_get_child(parent, (int32_t)i), text);
        if (found != NULL)
            return found;
    }
    return NULL;
}

/* 指定した種類の入力部品を、表示順に数えて探す。 */
static lv_obj_t *find_control(lv_obj_t *parent, const lv_obj_class_t *type, unsigned int *index) {
    if (lv_obj_check_type(parent, type)) {
        if (*index == 0)
            return parent;
        --*index;
    }
    uint32_t count = lv_obj_get_child_count(parent);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *found = find_control(lv_obj_get_child(parent, (int32_t)i), type, index);
        if (found != NULL)
            return found;
    }
    return NULL;
}

/* 設定画面から、何番目かの入力部品を取り出す。 */
static lv_obj_t *control(const lv_obj_class_t *type, unsigned int index) {
    lv_obj_t *obj = find_control(lv_layer_top(), type, &index);
    TEST_ASSERT_NOT_NULL(obj);
    return obj;
}

/* ラベルの親にあるボタンへ、クリックのイベントを送る。 */
static void click(lv_obj_t *root, const char *text) {
    lv_obj_t *label = find_label(root, text);
    TEST_ASSERT_NOT_NULL(label);
    /* 閉じる操作では対象自身が削除されるため、イベントの戻り値は使わない。 */
    (void)lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_CLICKED, NULL);
}

/* 実際の睡眠モード画面の変更ボタンから、設定画面を開く。 */
static void open_settings(void) {
    click(lv_screen_active(), "時刻・スヌーズを変更");
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_display);
}

/* 初期値がカードと入力部品へ反映され、休日の時刻入力は無効であることを確認する。
 */
static void test_initial_values(void) {
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "平日 6:30"));
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "休日 オフ"));
    open_settings();
    TEST_ASSERT_EQUAL_UINT32(6, lv_roller_get_selected(control(&lv_roller_class, 0)));
    TEST_ASSERT_EQUAL_UINT32(30, lv_roller_get_selected(control(&lv_roller_class, 1)));
    TEST_ASSERT_TRUE(lv_obj_is_checked(control(&lv_switch_class, 0)));
    TEST_ASSERT_FALSE(lv_obj_is_checked(control(&lv_switch_class, 1)));
    TEST_ASSERT_TRUE(lv_obj_is_disabled(control(&lv_roller_class, 2)));
    TEST_ASSERT_EQUAL_UINT32(0, lv_dropdown_get_selected(control(&lv_dropdown_class, 0)));
    TEST_ASSERT_EQUAL_UINT32(3, lv_dropdown_get_selected(control(&lv_dropdown_class, 1)));
}

/* 適用操作で時刻とスヌーズを更新し、カードと再度開いた入力欄にも反映する。 */
static void test_apply_updates_card_and_reopened_controls(void) {
    open_settings();
    lv_roller_set_selected(control(&lv_roller_class, 0), 23, LV_ANIM_OFF);
    lv_roller_set_selected(control(&lv_roller_class, 1), 59, LV_ANIM_OFF);
    lv_obj_t *weekend = control(&lv_switch_class, 1);
    lv_obj_set_checked(weekend, true);
    (void)lv_obj_send_event(weekend, LV_EVENT_VALUE_CHANGED, NULL);
    TEST_ASSERT_FALSE(lv_obj_is_disabled(control(&lv_roller_class, 2)));
    lv_roller_set_selected(control(&lv_roller_class, 2), 7, LV_ANIM_OFF);
    lv_roller_set_selected(control(&lv_roller_class, 3), 10, LV_ANIM_OFF);
    lv_dropdown_set_selected(control(&lv_dropdown_class, 0), 2);
    lv_dropdown_set_selected(control(&lv_dropdown_class, 1), 5);
    click(lv_layer_top(), "適用する");

    TEST_ASSERT_FALSE(nk_modal_is_open());
    nk_alarm_settings settings = nk_ui_alarm_get_settings();
    TEST_ASSERT_EQUAL_INT(23, settings.weekday.hour);
    TEST_ASSERT_EQUAL_INT(59, settings.weekday.minute);
    TEST_ASSERT_TRUE(settings.weekend.enabled);
    TEST_ASSERT_EQUAL_INT(7, settings.weekend.hour);
    TEST_ASSERT_EQUAL_INT(10, settings.weekend.minute);
    TEST_ASSERT_EQUAL_INT(15, settings.snooze_min);
    TEST_ASSERT_EQUAL_INT(5, settings.max_count);
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "平日 23:59"));
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "休日 7:10"));
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "スヌーズ 15分・5回まで"));
    open_settings();
    TEST_ASSERT_EQUAL_UINT32(23, lv_roller_get_selected(control(&lv_roller_class, 0)));
    TEST_ASSERT_EQUAL_UINT32(5, lv_dropdown_get_selected(control(&lv_dropdown_class, 1)));
}

/* キャンセルと戻る操作では、編集途中の値を設定に反映しない。 */
static void test_cancel_and_back_discard_edits(void) {
    open_settings();
    lv_roller_set_selected(control(&lv_roller_class, 0), 12, LV_ANIM_OFF);
    click(lv_layer_top(), "キャンセル");
    TEST_ASSERT_EQUAL_INT(6, nk_ui_alarm_get_settings().weekday.hour);
    open_settings();
    lv_roller_set_selected(control(&lv_roller_class, 0), 20, LV_ANIM_OFF);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_FALSE(nk_modal_is_open());
    TEST_ASSERT_EQUAL_INT(6, nk_ui_alarm_get_settings().weekday.hour);
}

/* 回数0では長さの選択を無効にし、適用後はスヌーズなしと表示する。 */
static void test_zero_snooze_count(void) {
    open_settings();
    lv_obj_t *count = control(&lv_dropdown_class, 1);
    lv_dropdown_set_selected(count, 0);
    (void)lv_obj_send_event(count, LV_EVENT_VALUE_CHANGED, NULL);
    TEST_ASSERT_TRUE(lv_obj_is_disabled(control(&lv_dropdown_class, 0)));
    click(lv_layer_top(), "適用する");
    TEST_ASSERT_EQUAL_INT(0, nk_ui_alarm_get_settings().max_count);
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "スヌーズなし"));
}

/* 不正な値の反映は拒否し、正常な値は画面を切り替えても保持する。 */
static void test_validation_and_navigation(void) {
    nk_alarm_settings settings = nk_ui_alarm_get_settings();
    settings.weekday.hour = 24;
    TEST_ASSERT_FALSE(nk_ui_alarm_set_settings(&settings));
    TEST_ASSERT_FALSE(nk_ui_alarm_set_settings(NULL));
    TEST_ASSERT_EQUAL_INT(6, nk_ui_alarm_get_settings().weekday.hour);
    settings.weekday.hour = 9;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&settings));
    for (int i = 0; i < 10; ++i) {
        open_settings();
        nk_ui_open(NK_UI_HOME);
        TEST_ASSERT_FALSE(nk_modal_is_open());
        nk_ui_open(NK_UI_NIGHT);
        TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "平日 9:30"));
        lv_refr_now(s_display);
    }
}

/* 大きな文字と小さな画面でも、設定画面を開いて閉じられることを確認する。 */
static void test_small_display_and_large_font(void) {
    lv_display_set_resolution(s_display, 360, 640);
    nk_theme_set_font_scale(NK_FONT_SCALE_140);
    nk_ui_open(NK_UI_NIGHT);
    open_settings();
    lv_obj_t *cancel_label = find_label(lv_layer_top(), "キャンセル");
    TEST_ASSERT_NOT_NULL(cancel_label);
    lv_obj_t *cancel_button = lv_obj_get_parent(cancel_label);
    lv_obj_t *panel = lv_obj_get_parent(cancel_button);
    lv_obj_scroll_to_view_recursive(cancel_button, LV_ANIM_OFF);
    lv_refr_now(s_display);
    lv_area_t button_area;
    lv_area_t panel_area;
    lv_obj_get_coords(cancel_button, &button_area);
    lv_obj_get_coords(panel, &panel_area);
    TEST_ASSERT_TRUE(button_area.y1 >= panel_area.y1);
    TEST_ASSERT_TRUE(button_area.y2 <= panel_area.y2);
    TEST_ASSERT_TRUE(nk_ui_back());
    lv_display_set_resolution(s_display, TEST_WIDTH, TEST_HEIGHT);
}

/* LVGLをメモリー上で動かし、入力操作と画面切り替えを確認する。 */
int main(void) {
    lv_init();
    s_display = lv_display_create(TEST_WIDTH, TEST_HEIGHT);
    lv_display_set_color_format(s_display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(s_display, s_framebuffer, NULL, sizeof(s_framebuffer),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_display, flush_cb);
    nk_theme_init(NULL, 0, NULL, 0);
    nk_ui_init();

    UNITY_BEGIN();
    RUN_TEST(test_initial_values);
    RUN_TEST(test_apply_updates_card_and_reopened_controls);
    RUN_TEST(test_cancel_and_back_discard_edits);
    RUN_TEST(test_zero_snooze_count);
    RUN_TEST(test_validation_and_navigation);
    RUN_TEST(test_small_display_and_large_font);
    int failures = UNITY_END();

    nk_ui_deinit();
    nk_theme_deinit();
    lv_deinit();
    return failures;
}
