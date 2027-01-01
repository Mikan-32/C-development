#define SDL_MAIN_HANDLED

#include "android_alarm_schedule.h"
#include "android_lvgl.h"
#include "data_alarm_settings.h"
#include "nk_db.h"
#include "nk_widgets.h"
#include "ui.h"
#include "ui_alarm.h"
#include "unity.h"

#include <SDL3/SDL_main.h>
#include <math.h>
#include <string.h>

static SDL_Surface *s_surface;
static SDL_Renderer *s_renderer;
static nk_data *s_data;
static nk_android_lvgl *s_ui;

static int s_apply_calls;
static nk_result s_apply_result;

/* OS予約は別のテストで確認し、このテストでは描画側への結果通知を代行する。 */
nk_result nk_android_alarm_apply(const nk_alarm_settings *settings, nk_alarm_next *out_next) {
    ++s_apply_calls;
    if (s_apply_result != NK_OK)
        return s_apply_result;
    *out_next = (nk_alarm_next){.enabled = settings->weekday.enabled || settings->weekend.enabled,
                                .days_ahead = 0,
                                .hour = settings->weekday.hour,
                                .minute = settings->weekday.minute};
    return NK_OK;
}

void setUp(void);
void tearDown(void);

/* 実物のSDLをウィンドウなしで初期化し、暗号化したメモリーDBを用意する。 */
void setUp(void) {
    s_apply_calls = 0;
    s_apply_result = NK_OK;
    s_surface = NULL;
    s_renderer = NULL;
    s_data = NULL;
    s_ui = NULL;
    SDL_SetMainReady();
    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy"));
    TEST_ASSERT_TRUE_MESSAGE(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
    s_surface = SDL_CreateSurface(780, 1688, SDL_PIXELFORMAT_XRGB8888);
    TEST_ASSERT_NOT_NULL(s_surface);
    s_renderer = SDL_CreateSoftwareRenderer(s_surface);
    TEST_ASSERT_NOT_NULL(s_renderer);
    static const char key[] = "android-ui-test-key";
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&s_data, ":memory:", key, sizeof(key) - 1));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(s_data));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_db_bind(s_data));
}

/* UIを先に終了し、そのあと借用元の描画先とDBを解放する。 */
void tearDown(void) {
    nk_android_lvgl_destroy(s_ui);
    s_ui = NULL;
    nk_db_close();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(s_data));
    s_data = NULL;
    SDL_DestroyRenderer(s_renderer);
    SDL_DestroySurface(s_surface);
    SDL_Quit();
}

/* 実物の日本語フォントと、用意したDBで共有UIを作る。 */
static void create_ui(void) {
    TEST_ASSERT_EQUAL_INT(
        NK_OK, nk_android_lvgl_create(s_renderer, s_data, NK_ANDROID_UI_TEST_FONT, &s_ui));
    TEST_ASSERT_NOT_NULL(s_ui);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
}

/* 指定した文面のラベルを、画面の部品から探す。 */
static lv_obj_t *find_label(lv_obj_t *root, const char *text) {
    if (lv_obj_check_type(root, &lv_label_class) && strcmp(lv_label_get_text(root), text) == 0)
        return root;
    uint32_t count = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *found = find_label(lv_obj_get_child(root, (int32_t)i), text);
        if (found != NULL)
            return found;
    }
    return NULL;
}

/* 設定ボタンが見える位置まで、睡眠モード画面をスクロールする。 */
static void open_night(void) {
    nk_ui_open(NK_UI_NIGHT);
    lv_obj_update_layout(lv_screen_active());
    nk_ui_scroll_by(-2000);
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
}

/* ラベルの親のボタンの中心を、2倍サイズのSDL描画先の座標へ変換する。 */
static SDL_FPoint button_position(const char *label_text) {
    lv_obj_t *label = find_label(lv_screen_active(), label_text);
    TEST_ASSERT_NOT_NULL(label);
    lv_area_t area;
    lv_obj_get_coords(lv_obj_get_parent(label), &area);
    TEST_ASSERT_TRUE(area.y1 >= 0 && area.y2 < NK_ANDROID_UI_HEIGHT);
    SDL_FPoint point;
    TEST_ASSERT_TRUE(SDL_RenderCoordinatesToWindow(s_renderer, (float)(area.x1 + area.x2) / 2.0f,
                                                   (float)(area.y1 + area.y2) / 2.0f, &point.x,
                                                   &point.y));
    return point;
}

/* SDLの押す・離すイベントを、橋渡し処理へ送る。 */
static void send_button(SDL_EventType type, SDL_FPoint point) {
    SDL_Event event = {0};
    event.type = type;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = point.x;
    event.button.y = point.y;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_event(s_ui, &event));
}

/* 描画の間に押す・離すが両方届いても、1回のタップとして処理する。 */
static void tap(const char *label) {
    SDL_FPoint point = button_position(label);
    send_button(SDL_EVENT_MOUSE_BUTTON_DOWN, point);
    send_button(SDL_EVENT_MOUSE_BUTTON_UP, point);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
}

/* 初期化時に保存した設定を読み込み、日本語フォントで描画できることを確認する。
 */
static void test_load_and_draw(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    saved.weekday.hour = 12;
    saved.weekday.minute = 34;
    saved.max_count = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_save(s_data, &saved));
    create_ui();
    TEST_ASSERT_EQUAL_INT(NK_UI_HOME, nk_ui_current());
    TEST_ASSERT_EQUAL_INT(12, nk_ui_alarm_get_settings().weekday.hour);
    TEST_ASSERT_EQUAL_INT(34, nk_ui_alarm_get_settings().weekday.minute);
    TEST_ASSERT_EQUAL_INT(0, nk_ui_alarm_get_settings().max_count);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, *(const uint32_t *)s_surface->pixels & 0x00ffffffU);
}

/* 物理座標と論理座標を変換し、短いタップで設定画面を開くことを確認する。 */
static void test_fast_tap_opens_settings(void) {
    create_ui();
    open_night();
    tap("時刻・スヌーズを変更");
    TEST_ASSERT_TRUE(nk_modal_is_open());
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_FALSE(nk_modal_is_open());
}

/* 計測とデータ管理の操作は、確認画面への要求に変わることを確認する。 */
static void test_actions_request_check_screen(void) {
    create_ui();
    open_night();
    tap("計測・結果を開く");
    TEST_ASSERT_TRUE(nk_android_lvgl_take_check_request(s_ui));
    TEST_ASSERT_FALSE(nk_android_lvgl_take_check_request(s_ui));
    nk_open_privacy_modal();
    TEST_ASSERT_FALSE(nk_modal_is_open());
    TEST_ASSERT_TRUE(nk_android_lvgl_take_check_request(s_ui));
}

/* 背景移行で押下を解除した場合、復帰後の離すイベントだけではクリックしない。 */
static void test_reset_discards_pressed_input(void) {
    create_ui();
    open_night();
    SDL_FPoint point = button_position("時刻・スヌーズを変更");
    send_button(SDL_EVENT_MOUSE_BUTTON_DOWN, point);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    nk_android_lvgl_reset_input(s_ui);
    send_button(SDL_EVENT_MOUSE_BUTTON_UP, point);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_FALSE(nk_modal_is_open());
    tap("時刻・スヌーズを変更");
    TEST_ASSERT_TRUE(nk_modal_is_open());
}

/* 不正な入力や大量の入力の後にも、次の正しい操作を受け付ける。 */
static void test_invalid_and_excess_input(void) {
    create_ui();
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_lvgl_event(s_ui, NULL));
    SDL_Event invalid = {0};
    invalid.type = SDL_EVENT_MOUSE_MOTION;
    invalid.motion.x = NAN;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_lvgl_event(s_ui, &invalid));
    SDL_FPoint point = {0.0f, 0.0f};
    for (int i = 0; i < 100; ++i) {
        send_button(SDL_EVENT_MOUSE_BUTTON_DOWN, point);
        send_button(SDL_EVENT_MOUSE_BUTTON_UP, point);
    }
    nk_android_lvgl_reset_input(s_ui);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    open_night();
    tap("時刻・スヌーズを変更");
    TEST_ASSERT_TRUE(nk_modal_is_open());
}

/* 初期化失敗・重複作成・設定画面を開いたままの終了後も、作り直せることを確認する。
 */
static void test_lifecycle_and_failed_creation(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT,
                          nk_android_lvgl_create(NULL, s_data, NK_ANDROID_UI_TEST_FONT, &s_ui));
    TEST_ASSERT_NULL(s_ui);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO,
                          nk_android_lvgl_create(s_renderer, s_data, "missing-font.ttf", &s_ui));
    TEST_ASSERT_NULL(s_ui);
    create_ui();
    nk_android_lvgl *other = NULL;
    TEST_ASSERT_EQUAL_INT(
        NK_ERROR_ALREADY_RUNNING,
        nk_android_lvgl_create(s_renderer, s_data, NK_ANDROID_UI_TEST_FONT, &other));
    TEST_ASSERT_NULL(other);
    open_night();
    tap("時刻・スヌーズを変更");
    TEST_ASSERT_TRUE(nk_modal_is_open());
    nk_android_lvgl_destroy(s_ui);
    s_ui = NULL;
    nk_alarm_settings loaded;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &loaded));
    create_ui();
    TEST_ASSERT_FALSE(nk_modal_is_open());
}

/* 設定変更と復帰だけで再予約し、失敗・成功・オフの状態をカードへ表示する。 */
static void test_alarm_schedule_status_and_retry(void) {
    s_apply_result = NK_ERROR_PERMISSION_REQUIRED;
    create_ui();
    nk_ui_open(NK_UI_NIGHT);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_NOT_NULL(
        find_label(lv_screen_active(),
                   "予約を更新できません。正確なアラームと通知の許可を確認してください。"));
    TEST_ASSERT_EQUAL_INT(1, s_apply_calls);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_EQUAL_INT(1, s_apply_calls);
    nk_alarm_settings settings = nk_ui_alarm_get_settings();
    settings.weekday.hour = 7;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&settings));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_EQUAL_INT(2, s_apply_calls);
    s_apply_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_activate(s_ui));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_EQUAL_INT(3, s_apply_calls);
    TEST_ASSERT_NOT_NULL(find_label(
        lv_screen_active(), "予約を更新できませんでした。以前の予約が残っている場合があります。"));
    s_apply_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_activate(s_ui));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_EQUAL_INT(4, s_apply_calls);
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "次回のアラームを予約しました。"));
    settings.weekday.enabled = false;
    settings.weekend.enabled = false;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&settings));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_EQUAL_INT(5, s_apply_calls);
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "アラームの予約はありません。"));
    settings.weekday.enabled = true;
    s_apply_result = NK_ERROR_NOT_RUNNING;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&settings));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_lvgl_draw(s_ui));
    TEST_ASSERT_EQUAL_INT(6, s_apply_calls);
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "予約更新は日時変換の接続待ちです。"));
}

/* SDLのソフトウェア描画先を使い、Android用のUI橋渡しをPCでも確認する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_alarm_schedule_status_and_retry);
    RUN_TEST(test_load_and_draw);
    RUN_TEST(test_fast_tap_opens_settings);
    RUN_TEST(test_actions_request_check_screen);
    RUN_TEST(test_reset_discards_pressed_input);
    RUN_TEST(test_invalid_and_excess_input);
    RUN_TEST(test_lifecycle_and_failed_creation);
    return UNITY_END();
}
