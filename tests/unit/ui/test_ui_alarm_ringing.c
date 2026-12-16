#include "ui_alarm_ringing.h"

#include "nk_theme.h"
#include "ui.h"
#include "unity.h"

#include <stdint.h>
#include <string.h>

void setUp(void);

void tearDown(void);

#define TEST_WIDTH 390
#define TEST_HEIGHT 844

static uint32_t s_framebuffer[TEST_WIDTH * TEST_HEIGHT];
static lv_display_t *s_display;
static nk_alarm s_alarm;
static nk_ui_alarm_ringing_view s_view;
static int s_stop_requests;

// メモリー上への描画が完了したことをLVGLへ知らせる。
static void flush_cb(lv_display_t *display, const lv_area_t *area,
                     uint8_t *pixels) {
  (void)area;
  (void)pixels;
  lv_display_flush_ready(display);
}

// 停止操作の依頼が、指定した操作先へ届いた回数を記録する。
static void on_stop_clicked(lv_event_t *event) {
  int *requests = lv_event_get_user_data(event);
  (*requests)++;
}

// 各テストで使う、通常の鳴動画面の設定を作る。
static nk_ui_alarm_ringing_config make_config(void) {
  nk_ui_alarm_ringing_config config = {.alarm = &s_alarm,
                                       .clock_text = "06:30",
                                       .on_stop = on_stop_clicked,
                                       .userdata = &s_stop_requests};

  return config;
}

// 通常の鳴動画面を作り、メモリー上へ描画する。
static void build_screen(void) {
  nk_ui_alarm_ringing_config config = make_config();

  TEST_ASSERT_TRUE(
      nk_ui_alarm_ringing_build(lv_screen_active(), &config, &s_view));

  lv_refr_now(s_display);
}

// 各テストの前に、前回の部品を消して鳴動中の状態を用意する。
void setUp(void) {
  lv_obj_clean(lv_screen_active());
  s_alarm = (nk_alarm){0};
  s_view = (nk_ui_alarm_ringing_view){0};
  s_stop_requests = 0;

  TEST_ASSERT_TRUE(nk_alarm_start(&s_alarm, 3));
}

// 共通UIと画面部品を破棄し、保存していた参照を解除する。
void tearDown(void) {
  nk_ui_deinit();
  lv_obj_clean(lv_screen_active());
  s_view = (nk_ui_alarm_ringing_view){0};
}

// 停止ボタンは依頼を送るだけで、アラームの状態を勝手に停止へ変えない。
static void test_stop_requests_backend_without_stopping_alarm(void) {
  build_screen();

  TEST_ASSERT_FALSE(lv_obj_has_state(s_view.stop_button, LV_STATE_DISABLED));

  (void)lv_obj_send_event(s_view.stop_button, LV_EVENT_CLICKED, NULL);

  TEST_ASSERT_EQUAL_INT(1, s_stop_requests);
  TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_alarm.state);
}

// 停止確認中はボタンを無効にし、確認待ちを解除したら有効に戻す。
static void test_pending_disables_stop_button(void) {
  build_screen();

  nk_ui_alarm_ringing_set_stop_status(&s_view, true, false);

  TEST_ASSERT_TRUE(lv_obj_has_state(s_view.stop_button, LV_STATE_DISABLED));
  TEST_ASSERT_EQUAL_STRING(
      "停止中", lv_label_get_text(lv_obj_get_child(s_view.stop_button, 0)));

  nk_ui_alarm_ringing_set_stop_status(&s_view, false, false);

  TEST_ASSERT_FALSE(lv_obj_has_state(s_view.stop_button, LV_STATE_DISABLED));
}

// 停止が失敗した後は、再操作の案内と有効な停止ボタンを表示する。
static void test_failed_stop_can_be_retried(void) {
  build_screen();
  nk_ui_alarm_ringing_set_stop_status(&s_view, true, false);
  nk_ui_alarm_ringing_set_stop_status(&s_view, false, true);

  TEST_ASSERT_FALSE(lv_obj_has_state(s_view.stop_button, LV_STATE_DISABLED));
  TEST_ASSERT_EQUAL_STRING("もう一度止める", lv_label_get_text(lv_obj_get_child(
                                                 s_view.stop_button, 0)));

  (void)lv_obj_send_event(s_view.stop_button, LV_EVENT_CLICKED, NULL);

  TEST_ASSERT_EQUAL_INT(1, s_stop_requests);
  TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_alarm.state);
}

// 停止処理が接続されていない場合は、押せるボタンとして表示しない。
static void test_missing_handler_disables_stop_button(void) {
  nk_ui_alarm_ringing_config config = make_config();
  config.on_stop = NULL;

  TEST_ASSERT_TRUE(
      nk_ui_alarm_ringing_build(lv_screen_active(), &config, &s_view));

  TEST_ASSERT_TRUE(lv_obj_has_state(s_view.stop_button, LV_STATE_DISABLED));
  TEST_ASSERT_EQUAL_STRING("停止処理は接続待ちです",
                           lv_label_get_text(s_view.status));
}

// 時計を更新でき、時刻が分からない場合は代替表示になることを確認する。
static void test_clock_can_be_updated(void) {
  build_screen();

  nk_ui_alarm_ringing_set_clock(&s_view, "07:05");
  TEST_ASSERT_EQUAL_STRING("07:05", lv_label_get_text(s_view.clock));

  nk_ui_alarm_ringing_set_clock(&s_view, NULL);
  TEST_ASSERT_EQUAL_STRING("--:--", lv_label_get_text(s_view.clock));

  nk_ui_alarm_ringing_set_clock(&s_view, "");
  TEST_ASSERT_EQUAL_STRING("--:--", lv_label_get_text(s_view.clock));
}

// 停止中やスヌーズ待ちの状態を、鳴動中の画面として作らない。
static void test_only_ringing_alarm_can_be_displayed(void) {
  nk_ui_alarm_ringing_config config = make_config();
  uint32_t before = lv_obj_get_child_count(lv_screen_active());

  TEST_ASSERT_TRUE(nk_alarm_stop(&s_alarm));
  TEST_ASSERT_FALSE(
      nk_ui_alarm_ringing_build(lv_screen_active(), &config, &s_view));

  TEST_ASSERT_TRUE(nk_alarm_start(&s_alarm, 3));
  TEST_ASSERT_TRUE(nk_alarm_snooze(&s_alarm));
  TEST_ASSERT_FALSE(
      nk_ui_alarm_ringing_build(lv_screen_active(), &config, &s_view));

  TEST_ASSERT_EQUAL_UINT32(before, lv_obj_get_child_count(lv_screen_active()));
}

// 不正な引数で画面を作らず、NULLを渡した更新操作も安全に終了する。
static void test_invalid_arguments_are_rejected(void) {
  nk_ui_alarm_ringing_config config = make_config();

  TEST_ASSERT_FALSE(nk_ui_alarm_ringing_build(NULL, &config, &s_view));
  TEST_ASSERT_FALSE(
      nk_ui_alarm_ringing_build(lv_screen_active(), NULL, &s_view));
  TEST_ASSERT_FALSE(
      nk_ui_alarm_ringing_build(lv_screen_active(), &config, NULL));

  config.alarm = NULL;

  TEST_ASSERT_FALSE(
      nk_ui_alarm_ringing_build(lv_screen_active(), &config, &s_view));

  nk_ui_alarm_ringing_set_clock(NULL, "06:30");
  nk_ui_alarm_ringing_set_stop_status(NULL, true, false);
}

// 画面内に、指定した文章のラベルがあるかを再帰的に調べる。
static bool contains_label(lv_obj_t *object, const char *text) {
  if (lv_obj_check_type(object, &lv_label_class) &&
      strcmp(lv_label_get_text(object), text) == 0)
    return true;

  uint32_t count = lv_obj_get_child_count(object);

  for (uint32_t i = 0; i < count; i++)
    if (contains_label(lv_obj_get_child(object, i), text))
      return true;

  return false;
}

// 鳴動中は戻れず、停止を確認した後はホームへ戻れることを確認する。
static void test_ringing_screen_blocks_back_until_stopped(void) {
  nk_ui_init();

  TEST_ASSERT_TRUE(
      nk_ui_alarm_ringing_open(&s_alarm, on_stop_clicked, &s_stop_requests));
  TEST_ASSERT_EQUAL_INT(NK_UI_ALARM_RINGING, nk_ui_current());

  TEST_ASSERT_FALSE(nk_ui_back());
  TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_alarm.state);
  TEST_ASSERT_EQUAL_INT(0, s_stop_requests);

  TEST_ASSERT_TRUE(nk_alarm_stop(&s_alarm));
  TEST_ASSERT_TRUE(nk_ui_back());
  TEST_ASSERT_EQUAL_INT(NK_UI_HOME, nk_ui_current());

  // 画面を閉じた後にもタイマー処理を進め、破棄済み部品へ触れないことを確認する。
  lv_tick_inc(1100);
  (void)lv_timer_handler();
  TEST_ASSERT_EQUAL_INT(NK_UI_HOME, nk_ui_current());
}

// 再描画しても、停止失敗や停止確認中の表示が保持されることを確認する。
static void test_stop_status_survives_screen_refresh(void) {
  nk_ui_init();

  TEST_ASSERT_TRUE(
      nk_ui_alarm_ringing_open(&s_alarm, on_stop_clicked, &s_stop_requests));

  nk_ui_alarm_ringing_set_active_stop_status(false, true);
  nk_ui_refresh();

  TEST_ASSERT_TRUE(contains_label(lv_screen_active(), "もう一度止める"));

  nk_ui_alarm_ringing_set_active_stop_status(true, false);
  nk_ui_refresh();

  TEST_ASSERT_TRUE(contains_label(lv_screen_active(), "停止中"));
}

// ウィンドウを作らず、メモリー上の表示先で画面のテストを実行する。
int main(void) {
  lv_init();

  s_display = lv_display_create(TEST_WIDTH, TEST_HEIGHT);

  if (s_display == NULL)
    return 1;

  lv_display_set_color_format(s_display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(s_display, s_framebuffer, NULL, sizeof(s_framebuffer),
                         LV_DISPLAY_RENDER_MODE_DIRECT);
  lv_display_set_flush_cb(s_display, flush_cb);

  nk_theme_init(NULL, 0, NULL, 0);

  UNITY_BEGIN();
  RUN_TEST(test_stop_requests_backend_without_stopping_alarm);
  RUN_TEST(test_pending_disables_stop_button);
  RUN_TEST(test_failed_stop_can_be_retried);
  RUN_TEST(test_missing_handler_disables_stop_button);
  RUN_TEST(test_clock_can_be_updated);
  RUN_TEST(test_only_ringing_alarm_can_be_displayed);
  RUN_TEST(test_invalid_arguments_are_rejected);
  RUN_TEST(test_ringing_screen_blocks_back_until_stopped);
  RUN_TEST(test_stop_status_survives_screen_refresh);
  int failures = UNITY_END();

  nk_theme_deinit();
  lv_deinit();
  return failures;
}
