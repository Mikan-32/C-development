#include "nk_theme.h"
#include "ui_sound.h"
#include "unity.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <string.h>

static lv_display_t *s_display;

// 指定した文字のラベルを、画面の子孫から探す。
static lv_obj_t *find_text(lv_obj_t *parent, const char *text) {
    if (lv_obj_check_type(parent, &lv_label_class) && strcmp(lv_label_get_text(parent), text) == 0)
        return parent;

    uint32_t count = lv_obj_get_child_count(parent);

    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *found = find_text(lv_obj_get_child(parent, (int32_t)i), text);

        if (found != NULL)
            return found;
    }

    return NULL;
}

// 指定した部品の種類を、画面の子孫から探す。
static lv_obj_t *find_class(lv_obj_t *parent, const lv_obj_class_t *class_p) {
    if (lv_obj_check_type(parent, class_p))
        return parent;

    uint32_t count = lv_obj_get_child_count(parent);

    for (uint32_t i = 0; i < count; ++i) {
        lv_obj_t *found = find_class(lv_obj_get_child(parent, (int32_t)i), class_p);

        if (found != NULL)
            return found;
    }

    return NULL;
}

// ラベルを持つボタンやタイルへ、クリックを送る。
static void click_text(const char *text) {
    lv_obj_t *label = find_text(lv_screen_active(), text);
    TEST_ASSERT_NOT_NULL(label);

    (void)lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_CLICKED, NULL);
}

// 毎回、実機の音声出力を使わずにカードを作り、選択値をそろえる。
void setUp(void) {
    nk_ui_sound_shutdown();
    lv_obj_clean(lv_screen_active());

    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));

    nk_ui_sound_build_card(lv_screen_active());
    click_text("ホワイトノイズ");
    click_text("30分");

    lv_obj_t *slider = find_class(lv_screen_active(), &lv_slider_class);
    TEST_ASSERT_NOT_NULL(slider);

    lv_slider_set_value(slider, 45, LV_ANIM_OFF);
    (void)lv_obj_send_event(slider, LV_EVENT_VALUE_CHANGED, NULL);
}

// 音声のコールバックを終了させてから、画面の参照を解放する。
void tearDown(void) {
    nk_ui_sound_shutdown();
    lv_obj_clean(lv_screen_active());
}

// 画面を開いただけでは再生せず、同梱した4種類の音源を選択できる。
static void test_open_does_not_play_and_assets_are_enabled(void) {
    TEST_ASSERT_EQUAL_UINT32(0, SDL_WasInit(SDL_INIT_AUDIO));
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止中"));

    const char *names[] = {"雨", "波", "音楽", "川"};

    for (int i = 0; i < 4; ++i) {
        lv_obj_t *label = find_text(lv_screen_active(), names[i]);
        TEST_ASSERT_NOT_NULL(label);

        lv_obj_t *tile = lv_obj_get_parent(label);

        TEST_ASSERT_FALSE(lv_obj_has_state(tile, LV_STATE_DISABLED));
        TEST_ASSERT_TRUE(lv_obj_is_clickable(tile));
    }
}

// ノイズを選んで再生し、音量0でも再生中のまま、停止操作では停止する。
static void test_play_volume_and_stop(void) {
    click_text("ピンクノイズ");
    TEST_ASSERT_EQUAL_UINT32(0, SDL_WasInit(SDL_INIT_AUDIO));

    click_text("再生");
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止"));
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "再生中"));

    lv_obj_t *slider = find_class(lv_screen_active(), &lv_slider_class);

    lv_slider_set_value(slider, 0, LV_ANIM_OFF);
    (void)lv_obj_send_event(slider, LV_EVENT_VALUE_CHANGED, NULL);

    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "音量0・再生中"));

    click_text("停止");
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止中"));
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "再生"));
}

// 音源とタイマーの選択、再生状態は、カードを作り直しても保つ。
static void test_rebuild_preserves_playback_and_selection(void) {
    click_text("再生");
    click_text("ブラウンノイズ");
    click_text("60分");

    lv_obj_clean(lv_screen_active());
    TEST_ASSERT_NOT_EQUAL(0, SDL_WasInit(SDL_INIT_AUDIO));

    nk_ui_sound_build_card(lv_screen_active());
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止"));

    lv_obj_t *source = lv_obj_get_parent(find_text(lv_screen_active(), "ブラウンノイズ"));
    lv_obj_t *timer = lv_obj_get_parent(find_text(lv_screen_active(), "60分"));

    TEST_ASSERT_EQUAL_INT(2, lv_obj_get_style_border_width(source, 0));
    TEST_ASSERT_EQUAL_INT(2, lv_obj_get_style_border_width(timer, 0));

    click_text("停止");
}

// デバイスが開けない場合は案内を出し、次の操作で再試行できる。
static void test_device_failure_can_retry(void) {
    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "cs8_missing_audio_driver"));

    click_text("再生");

    TEST_ASSERT_NOT_NULL(
        find_text(lv_screen_active(), "音声の操作に失敗しました。もう一度お試しください。"));
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "再生"));
    TEST_ASSERT_EQUAL_UINT32(0, SDL_WasInit(SDL_INIT_AUDIO));

    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));

    click_text("再生");
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止"));
}

// 終了処理は繰り返せて、音声機能の参照を残さず、その後の再生もできる。
static void test_shutdown_releases_audio_and_can_restart(void) {
    click_text("再生");

    nk_ui_sound_shutdown();
    nk_ui_sound_shutdown();

    TEST_ASSERT_EQUAL_UINT32(0, SDL_WasInit(SDL_INIT_AUDIO));
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止中"));

    click_text("再生");
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止"));
}

// 4つのOggを再生中に切り替え、ノイズへも戻せることを確認する。
static void test_ogg_sources_play_and_switch(void) {
    const char *names[] = {"雨", "波", "音楽", "川"};

    click_text("雨");
    click_text("再生");

    for (int i = 0; i < 4; ++i) {
        click_text(names[i]);
        SDL_Delay(30);
        nk_ui_sound_update(true);
        TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止"));
        TEST_ASSERT_TRUE(nk_ui_sound_is_audible());
    }

    click_text("ホワイトノイズ");
    TEST_ASSERT_NOT_NULL(find_text(lv_screen_active(), "停止"));

    click_text("停止");
    TEST_ASSERT_FALSE(nk_ui_sound_is_audible());
}

// メモリー上の表示先で、操作イベントとSDLのダミー出力を確認する。
int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    lv_init();
    s_display = lv_display_create(390, 844);
    nk_theme_init(NULL, 0, NULL, 0);

    UNITY_BEGIN();
    RUN_TEST(test_open_does_not_play_and_assets_are_enabled);
    RUN_TEST(test_play_volume_and_stop);
    RUN_TEST(test_rebuild_preserves_playback_and_selection);
    RUN_TEST(test_device_failure_can_retry);
    RUN_TEST(test_shutdown_releases_audio_and_can_restart);
    RUN_TEST(test_ogg_sources_play_and_switch);
    int failures = UNITY_END();

    nk_ui_sound_shutdown();
    lv_obj_clean(lv_screen_active());
    nk_theme_deinit();
    lv_display_delete(s_display);
    lv_deinit();

    return failures;
}
