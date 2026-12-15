/*
 * 画面の単体テスト：すべての画面が開けて、描画でき、戻る先・記録操作・文字サイズが正しいこと
 * ウィンドウは使わず、メモリー上の表示先に描く。日本語フォントは読まない
 */
// clang-format off
#include <string.h>
#include "automode.h"
#include "curtain.h"
#include "data_session.h"
#include "lvgl.h"
#include "nk_app_state.h"
#include "nk_db.h"
#include "nk_events.h"
#include "nk_theme.h"
#include "nk_ui_store.h"
#include "nk_widgets.h"
#include "ui.h"
#include "unity.h"
// clang-format on

#define W 390
#define H 844

static uint32_t s_framebuffer[W * H]; /* XRGB8888（4 バイトそろえ） */
static lv_display_t *s_display;

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    (void)area;
    (void)px_map;
    lv_display_flush_ready(disp);
}

void setUp(void) {
    nk_modal_close();
    nk_theme_set_font_scale(NK_FONT_SCALE_100);
    nk_ui_store_init();
}

void tearDown(void) {
    nk_modal_close();
    nk_theme_set_font_scale(NK_FONT_SCALE_100);
}

static void test_every_screen_opens_and_draws(void) {
    for (int i = 0; i < NK_UI_SCREEN_COUNT; i++) {
        nk_ui_open((nk_ui_screen)i);
        TEST_ASSERT_EQUAL_INT(i, nk_ui_current());
        lv_refr_now(s_display);
    }
}

static void test_back_goes_to_the_parent_screen(void) {
    nk_ui_open(NK_UI_RECORD_DETAIL);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT(NK_UI_RECORD_DAY, nk_ui_current());

    nk_ui_open(NK_UI_AUTOMODE_SETUP);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT(NK_UI_BEDROOM, nk_ui_current());

    nk_ui_open(NK_UI_BEDROOM);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT(NK_UI_SETTINGS, nk_ui_current());

    /* タブの画面には戻る先がない */
    TEST_ASSERT_FALSE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT(NK_UI_SETTINGS, nk_ui_current());
}

static void test_date_navigation_blocks_future_and_edits_record(void) {
    /* 最新日（index 0）からは未来へ進めない */
    TEST_ASSERT_FALSE(nk_ui_store_can_next());
    TEST_ASSERT_FALSE(nk_ui_store_move_next());

    /* 過去日へは移動でき、再び最新日へ戻れる */
    TEST_ASSERT_TRUE(nk_ui_store_move_prev());
    TEST_ASSERT_EQUAL_INT(1, nk_ui_store_selected_index());
    TEST_ASSERT_TRUE(nk_ui_store_move_next());
    TEST_ASSERT_EQUAL_INT(0, nk_ui_store_selected_index());

    /* 目覚めの気分記録 */
    TEST_ASSERT_EQUAL_INT(0, nk_ui_store_selected()->mood);
    TEST_ASSERT_TRUE(nk_ui_store_set_mood(1));
    TEST_ASSERT_EQUAL_INT(1, nk_ui_store_selected()->mood);

    /* 1夜の記録削除 */
    int before = nk_ui_store_count();
    TEST_ASSERT_TRUE(nk_ui_store_delete_selected());
    TEST_ASSERT_EQUAL_INT(before - 1, nk_ui_store_count());
}

static void test_sub_modals_open_and_draw(void) {
    nk_open_help_st03();
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_display);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_FALSE(nk_modal_is_open());

    nk_open_advice_list_ad01(nk_ui_store_latest());
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_display);
    nk_modal_close();

    nk_open_morning_summary_nt04();
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_display);
    nk_modal_close();

    nk_open_privacy_modal();
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_display);
    nk_modal_close();

    nk_open_license_modal();
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_display);
    nk_modal_close();
}

static void test_store_loads_latest_from_sqlite_and_deletes(void) {
    const char *key = "ui_db_test_key";
    TEST_ASSERT_EQUAL_INT(0, nk_db_open(":memory:", key, (int)strlen(key)));

    nk_data *db = nk_db_get_data();
    TEST_ASSERT_NOT_NULL(db);

    int64_t id1 = 0;
    int64_t id2 = 0;
    nk_session_record rec1 = {
        .start_ms = 1730240000000LL,
        .tz_min = 540,
        .target_sleep_min = 420,
        .app_ver = "0.1.0",
        .algo_ver = "0.1.0",
    };
    nk_session_record rec2 = {
        .start_ms = 1730326400000LL,
        .tz_min = 540,
        .target_sleep_min = 420,
        .app_ver = "0.1.0",
        .algo_ver = "0.1.0",
    };
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_session_start(db, &rec1, &id1));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_session_finish(db, id1, 1730261600000LL, "2024-10-30",
                                                        NK_SESSION_END_USER_STOP, 0, 0));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_session_start(db, &rec2, &id2));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_session_finish(db, id2, 1730351600000LL, "2024-10-31",
                                                        NK_SESSION_END_USER_STOP, 0, 0));

    nk_ui_store_init();
    TEST_ASSERT_EQUAL_INT(2, nk_ui_store_count());
    TEST_ASSERT_EQUAL_INT64(id2, nk_ui_store_latest()->id);
    TEST_ASSERT_EQUAL_INT(-1, nk_ui_store_latest()->score);

    TEST_ASSERT_TRUE(nk_ui_store_delete_selected());
    TEST_ASSERT_FALSE(nk_data_session_exists(id2));
    TEST_ASSERT_EQUAL_INT(1, nk_data_session_count());

    nk_db_close();
}

static void test_font_scale_settings_work(void) {
    TEST_ASSERT_EQUAL_INT(NK_FONT_SCALE_100, nk_theme_get_font_scale());
    TEST_ASSERT_EQUAL_INT32(15, nk_theme_scale_px(15));

    nk_theme_set_font_scale(NK_FONT_SCALE_120);
    TEST_ASSERT_EQUAL_INT(NK_FONT_SCALE_120, nk_theme_get_font_scale());
    TEST_ASSERT_EQUAL_INT32(18, nk_theme_scale_px(15));

    nk_theme_set_font_scale(NK_FONT_SCALE_140);
    TEST_ASSERT_EQUAL_INT(NK_FONT_SCALE_140, nk_theme_get_font_scale());
    TEST_ASSERT_EQUAL_INT32(21, nk_theme_scale_px(15));

    nk_theme_set_font_scale(NK_FONT_SCALE_100);
    nk_ui_open(NK_UI_SETTINGS);
    lv_refr_now(s_display);
}

static nk_automode_curtain_conn s_ui_test_conn = NK_AUTOMODE_CONN_CONNECTED;
static bool s_ui_test_exact_alarm = true;

static nk_automode_curtain_conn ui_test_get_conn(void *ud) {
    (void)ud;
    return s_ui_test_conn;
}

static bool ui_test_can_exact_alarm(void *ud) {
    (void)ud;
    return s_ui_test_exact_alarm;
}

static void test_automode_screens_all_states_draw(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_curtain_init());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_init());

    nk_automode_ops ops = {0};
    ops.get_curtain_conn = ui_test_get_conn;
    ops.can_schedule_exact_alarm = ui_test_can_exact_alarm;
    nk_automode_set_ops(&ops);

    /* 1. 初期値オフの BR-01・BR-03 */
    s_ui_test_conn = NK_AUTOMODE_CONN_CONNECTED;
    s_ui_test_exact_alarm = true;
    nk_ui_open(NK_UI_BEDROOM);
    lv_refr_now(s_display);
    nk_ui_open(NK_UI_AUTOMODE_SETUP);
    lv_refr_now(s_display);

    /* 2. 有効化（オン）状態の BR-01・NT-01・ST-01 */
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_enable());
    nk_ui_open(NK_UI_BEDROOM);
    lv_refr_now(s_display);
    nk_ui_open(NK_UI_NIGHT);
    lv_refr_now(s_display);
    nk_ui_open(NK_UI_SETTINGS);
    lv_refr_now(s_display);

    /* 3. スキップ予定状態の BR-01 */
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_skip_next_open());
    nk_ui_open(NK_UI_BEDROOM);
    lv_refr_now(s_display);

    /* 4. 一時停止状態の BR-01・前提不足時の BR-03 */
    s_ui_test_conn = NK_AUTOMODE_CONN_DISCONNECTED;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_refresh_readiness());
    nk_ui_open(NK_UI_BEDROOM);
    lv_refr_now(s_display);
    nk_ui_open(NK_UI_AUTOMODE_SETUP);
    lv_refr_now(s_display);

    /* 後始末：オフに戻して既定 ops へ */
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_automode_disable());
    nk_automode_set_ops(NULL);
}

static int s_ime_calls = 0;
static bool s_ime_last_active = false;

static void on_test_ime_toggle(bool active, void *userdata) {
    (void)userdata;
    s_ime_calls++;
    s_ime_last_active = active;
}

static void test_high_dpi_safe_area_and_ime_hooks(void) {
    nk_theme_set_ui_scale(2.5f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.5f, nk_theme_get_ui_scale());
    TEST_ASSERT_EQUAL_INT32(25, nk_px(10));
    TEST_ASSERT_EQUAL_INT32(0, nk_px(0));
    TEST_ASSERT_EQUAL_INT32(-25, nk_px(-10));
    nk_theme_set_ui_scale(1.0f);
    TEST_ASSERT_EQUAL_INT32(10, nk_px(10));

    nk_ui_set_safe_insets(120, 60, 0, 0);
    int32_t t = -1, b = -1, l = -1, r = -1;
    nk_ui_get_safe_insets(&t, &b, &l, &r);
    TEST_ASSERT_EQUAL_INT32(120, t);
    TEST_ASSERT_EQUAL_INT32(60, b);
    TEST_ASSERT_EQUAL_INT32(0, l);
    TEST_ASSERT_EQUAL_INT32(0, r);
    nk_ui_set_safe_insets(0, 0, 0, 0);

    s_ime_calls = 0;
    s_ime_last_active = false;
    nk_ui_set_text_input_handler(on_test_ime_toggle, NULL);
    nk_ui_notify_text_input(true);
    TEST_ASSERT_TRUE(s_ime_last_active);
    TEST_ASSERT_EQUAL_INT(1, s_ime_calls);

    /* 画面遷移で IME は必ず閉じる */
    nk_ui_open(NK_UI_SETTINGS);
    TEST_ASSERT_FALSE(s_ime_last_active);
    TEST_ASSERT_EQUAL_INT(2, s_ime_calls);

    /* バッテリー状態が変わらない連続リフレッシュでイベントが無限発火しないこと */
    nk_app_state_refresh_battery();
    uint32_t before_bat = nk_events_push_count(NK_EVENT_BATTERY_STATE);
    nk_app_state_refresh_battery();
    TEST_ASSERT_EQUAL_UINT32(before_bat, nk_events_push_count(NK_EVENT_BATTERY_STATE));

    nk_ui_set_text_input_handler(NULL, NULL);
}

int main(void) {
    lv_init();
    s_display = lv_display_create(W, H);
    lv_display_set_color_format(s_display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(s_display, s_framebuffer, NULL, sizeof(s_framebuffer),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_display, flush_cb);
    nk_theme_init(NULL, 0, NULL, 0);
    nk_ui_init();

    UNITY_BEGIN();
    RUN_TEST(test_every_screen_opens_and_draws);
    RUN_TEST(test_back_goes_to_the_parent_screen);
    RUN_TEST(test_date_navigation_blocks_future_and_edits_record);
    RUN_TEST(test_sub_modals_open_and_draw);
    RUN_TEST(test_store_loads_latest_from_sqlite_and_deletes);
    RUN_TEST(test_font_scale_settings_work);
    RUN_TEST(test_automode_screens_all_states_draw);
    RUN_TEST(test_high_dpi_safe_area_and_ime_hooks);
    int failures = UNITY_END();

    nk_ui_deinit();
    nk_theme_deinit();
    lv_deinit();
    return failures;
}
