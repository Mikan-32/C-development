#include "data_alarm_settings.h"
#include "data_internal.h"
#include "nk_theme.h"
#include "nk_widgets.h"
#include "ui.h"
#include "ui_alarm.h"
#include "unity.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define TEST_DB  "nk_ui_alarm_storage_test.db"
#define TEST_KEY "ui-alarm-storage-unit-test-key"

static uint32_t s_framebuffer[390 * 844];
static nk_data *s_data;

void setUp(void);
void tearDown(void);

/* メモリー上の画面に対して、LVGLへ描画完了を知らせる。 */
static void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

/* テスト専用DBと補助ファイルだけを削除する。 */
static void remove_files(void) {
    const char *paths[] = {TEST_DB, TEST_DB "-wal", TEST_DB "-shm"};
    for (unsigned int i = 0; i < 3; ++i) {
        if (remove(paths[i]) != 0 && errno != ENOENT)
            TEST_FAIL_MESSAGE("Could not remove UI alarm settings test DB");
    }
}

/* 各テストに新しい暗号化DBを用意し、既存のUIへ接続する。 */
void setUp(void) {
    s_data = NULL;
    remove_files();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&s_data, TEST_DB, TEST_KEY, strlen(TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(s_data));
    nk_ui_init();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_ui_alarm_attach_database(s_data));
    nk_ui_open(NK_UI_NIGHT);
}

/* UIからDBへの参照を外したあと、所有するDBを閉じる。 */
void tearDown(void) {
    nk_ui_deinit();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(s_data));
    s_data = NULL;
    remove_files();
}

/* 指定した文面のラベルを探す。 */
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

/* ラベルの親のボタンにクリックを送る。閉じる操作の戻り値は使わない。 */
static void click(lv_obj_t *root, const char *text) {
    lv_obj_t *label = find_label(root, text);
    TEST_ASSERT_NOT_NULL(label);
    (void)lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_CLICKED, NULL);
}

/* 最初のローラーを見つけ、平日の時を変更する。 */
static lv_obj_t *find_first_roller(lv_obj_t *root) {
    if (lv_obj_check_type(root, &lv_roller_class))
        return root;
    uint32_t count = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *found = find_first_roller(lv_obj_get_child(root, (int32_t)i));
        if (found != NULL)
            return found;
    }
    return NULL;
}

/* 実際の設定画面を開き、平日の時を編集する。 */
static void edit_hour(uint32_t hour) {
    click(lv_screen_active(), "時刻・スヌーズを変更");
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_obj_t *roller = find_first_roller(lv_layer_top());
    TEST_ASSERT_NOT_NULL(roller);
    lv_roller_set_selected(roller, hour, LV_ANIM_OFF);
}

/* DBに保存された平日の時を読み取る。 */
static int saved_hour(void) {
    nk_alarm_settings saved;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_alarm_settings_load(s_data, &saved));
    return saved.weekday.hour;
}

/* 設定とDBを一度終了し、再度初期化しても全項目を復元する。 */
static void test_restart_restores_settings(void) {
    nk_alarm_settings saved = {
        .weekday = {false, 23, 59}, .weekend = {true, 0, 1}, .snooze_min = 15, .max_count = 5};
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    nk_ui_deinit();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(s_data));
    s_data = NULL;
    nk_ui_init();
    TEST_ASSERT_EQUAL_INT(6, nk_ui_alarm_get_settings().weekday.hour);
    TEST_ASSERT_EQUAL_INT(NK_OK,
                          nk_data_open_existing(&s_data, TEST_DB, TEST_KEY, strlen(TEST_KEY)));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_create_schema(s_data));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_ui_alarm_attach_database(s_data));
    nk_alarm_settings loaded = nk_ui_alarm_get_settings();
    TEST_ASSERT_FALSE(loaded.weekday.enabled);
    TEST_ASSERT_EQUAL_INT(23, loaded.weekday.hour);
    TEST_ASSERT_EQUAL_INT(59, loaded.weekday.minute);
    TEST_ASSERT_TRUE(loaded.weekend.enabled);
    TEST_ASSERT_EQUAL_INT(0, loaded.weekend.hour);
    TEST_ASSERT_EQUAL_INT(1, loaded.weekend.minute);
    TEST_ASSERT_EQUAL_INT(15, loaded.snooze_min);
    TEST_ASSERT_EQUAL_INT(5, loaded.max_count);
}

/* キャンセルした編集は、画面の設定にも保存済みの設定にも反映しない。 */
static void test_cancel_does_not_save(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    saved.weekday.hour = 9;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    edit_hour(12);
    click(lv_layer_top(), "キャンセル");
    TEST_ASSERT_EQUAL_INT(9, nk_ui_alarm_get_settings().weekday.hour);
    TEST_ASSERT_EQUAL_INT(9, saved_hour());
}

/* 保存失敗時は編集画面を残し、再試行が成功した場合だけ設定と表示を更新する。 */
static void test_save_failure_and_retry(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    saved.weekday.hour = 9;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    edit_hour(12);
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK, sqlite3_exec(s_data->database, "PRAGMA query_only=ON;", NULL, NULL, NULL));
    click(lv_layer_top(), "適用する");
    TEST_ASSERT_TRUE(nk_modal_is_open());
    TEST_ASSERT_EQUAL_INT(9, nk_ui_alarm_get_settings().weekday.hour);
    TEST_ASSERT_EQUAL_INT(9, saved_hour());
    lv_obj_t *error =
        find_label(lv_layer_top(), "設定を保存できませんでした。もう一度お試しください。");
    TEST_ASSERT_NOT_NULL(error);
    TEST_ASSERT_FALSE(lv_obj_is_hidden(error));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK, sqlite3_exec(s_data->database, "PRAGMA query_only=OFF;", NULL, NULL, NULL));
    click(lv_layer_top(), "適用する");
    TEST_ASSERT_FALSE(nk_modal_is_open());
    TEST_ASSERT_EQUAL_INT(12, nk_ui_alarm_get_settings().weekday.hour);
    TEST_ASSERT_EQUAL_INT(12, saved_hour());
    TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "平日 12:30"));
}

/* 新しい接続の読み込みに失敗しても、元の接続と設定を保持する。 */
static void test_failed_attach_keeps_previous_database(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    saved.weekday.hour = 9;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    nk_data *broken = NULL;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_open(&broken, ":memory:", TEST_KEY, strlen(TEST_KEY)));
    nk_result result = nk_ui_alarm_attach_database(broken);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_close(broken));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_DATABASE, result);
    TEST_ASSERT_EQUAL_INT(9, nk_ui_alarm_get_settings().weekday.hour);
    saved.weekday.hour = 10;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    TEST_ASSERT_EQUAL_INT(10, saved_hour());
}

/* 接続解除ではDBを閉じず、解除後の画面確認用の操作はDBへ書き込まない。 */
static void test_detach_does_not_close_database(void) {
    nk_alarm_settings saved = nk_alarm_settings_default();
    saved.weekday.hour = 9;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    nk_ui_alarm_detach_database();
    saved.weekday.hour = 12;
    TEST_ASSERT_TRUE(nk_ui_alarm_set_settings(&saved));
    TEST_ASSERT_EQUAL_INT(9, saved_hour());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_ui_alarm_attach_database(s_data));
    TEST_ASSERT_EQUAL_INT(9, nk_ui_alarm_get_settings().weekday.hour);
}

/* 既存のUIと本物の暗号化DBを接続して、保存・再起動・失敗時の動作を確認する。 */
int main(void) {
    lv_init();
    lv_display_t *display = lv_display_create(390, 844);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display, s_framebuffer, NULL, sizeof(s_framebuffer),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush_cb);
    nk_theme_init(NULL, 0, NULL, 0);
    UNITY_BEGIN();
    RUN_TEST(test_restart_restores_settings);
    RUN_TEST(test_cancel_does_not_save);
    RUN_TEST(test_save_failure_and_retry);
    RUN_TEST(test_failed_attach_keeps_previous_database);
    RUN_TEST(test_detach_does_not_close_database);
    int failures = UNITY_END();
    nk_theme_deinit();
    lv_deinit();
    return failures;
}
