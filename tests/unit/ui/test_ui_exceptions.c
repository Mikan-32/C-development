/*
 * Issue #34（CS-9 例外処理）単体テスト：
 * - UX-7 全 24 状態のメタ情報・画面描画
 * - AI-2 理由コード（Q01〜Q11）文言一致・優先順・ボタン有無・禁止語チェック
 * - 失敗表示が画面遷移を越えてユーザー確認/解決まで残ること
 * - 計測中断の DB 復旧検出と再開、電池注意、分析再実行、時刻早送り
 * - SDL_PushEvent によるコンポーネント→UI 状態伝達
 * - カーテン失敗・未確認が「成功」と表示されないこと
 */
// clang-format off
#include <SDL3/SDL.h>
#include <string.h>
#include "curtain.h"
#include "data.h"
#include "lvgl.h"
#include "nk_app_state.h"
#include "nk_db.h"
#include "nk_events.h"
#include "nk_theme.h"
#include "nk_ui_store.h"
#include "nk_ux7.h"
#include "nk_widgets.h"
#include "quality.h"
#include "ui.h"
#include "unity.h"
// clang-format on

#define W 390
#define H 844

static uint32_t s_fb[W * H];
static lv_display_t *s_disp;

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    (void)area;
    (void)px_map;
    lv_display_flush_ready(disp);
}

void setUp(void) {
    nk_modal_close();
    nk_events_reset_for_test();
    nk_app_state_init();
    nk_ui_store_init();
    nk_ui_open(NK_UI_HOME);
}

void tearDown(void) {
    nk_modal_close();
    nk_app_state_set_debug_state(NK_UX7_NONE);
}

static void test_all_24_ux7_states_metadata_and_render(void) {
    TEST_ASSERT_EQUAL_INT(24, (int)NK_UX7_COUNT);

    for (int i = 0; i < (int)NK_UX7_COUNT; i++) {
        const nk_ux7_state_meta *meta = nk_ux7_state_info((nk_ux7_state_id)i);
        TEST_ASSERT_NOT_NULL(meta);
        TEST_ASSERT_EQUAL_INT(i, (int)meta->id);
        TEST_ASSERT_NOT_NULL(meta->code);
        TEST_ASSERT_EQUAL_INT(i, (int)nk_ux7_state_from_code(meta->code));

        nk_app_state_set_debug_state(meta->id);
        nk_ui_open(meta->default_screen);
        TEST_ASSERT_EQUAL_INT((int)meta->default_screen, (int)nk_ui_current());
        lv_refr_now(s_disp);
    }

    TEST_ASSERT_EQUAL_INT((int)NK_UX7_NONE, (int)nk_ux7_state_from_code("ST-UNKNOWN"));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_NONE, (int)nk_ux7_state_from_code(NULL));
}

static void test_ai2_reason_codes_match_spec_and_no_forbidden_words(void) {
    /* AI-2 3 章と完全一致する文言チェック */
    TEST_ASSERT_EQUAL_STRING("マイクを使わずに計測しました。いびきは記録していません",
                             nk_ux7_reason_info(1)->message);
    TEST_ASSERT_EQUAL_STRING("この端末では体の動きを計測できませんでした",
                             nk_ux7_reason_info(2)->message);
    TEST_ASSERT_EQUAL_STRING("計測が 30 分より短かったため、分析していません",
                             nk_ux7_reason_info(3)->message);
    TEST_ASSERT_EQUAL_STRING("3:10〜4:40 は計測できていません（アプリが停止しました）",
                             nk_ux7_reason_info(4)->message);
    TEST_ASSERT_EQUAL_STRING("計測できた時間が全体の 7 割に届きませんでした",
                             nk_ux7_reason_info(5)->message);
    TEST_ASSERT_EQUAL_STRING("計測できた時間が 3 時間に届かなかったため、参考値です",
                             nk_ux7_reason_info(6)->message);
    TEST_ASSERT_EQUAL_STRING("スマホがベッドの上にないようでした", nk_ux7_reason_info(7)->message);
    TEST_ASSERT_EQUAL_STRING("通話などでマイクが使えない時間がありました",
                             nk_ux7_reason_info(8)->message);
    TEST_ASSERT_EQUAL_STRING("電池が残り 5% になったため、計測を止めました",
                             nk_ux7_reason_info(9)->message);
    TEST_ASSERT_EQUAL_STRING("傾向は 3 夜分の記録がそろうと表示されます",
                             nk_ux7_reason_info(10)->message);
    TEST_ASSERT_EQUAL_STRING("分析を完了できませんでした。データは保存されています",
                             nk_ux7_reason_info(11)->message);

    /* AI-2 3.3：ボタン（Q01, Q04, Q07, Q11）と文だけ（Q02, Q03, Q05, Q09, Q10）・なし（Q06, Q08）
     */
    TEST_ASSERT_TRUE(nk_ux7_reason_info(1)->action_is_button);
    TEST_ASSERT_FALSE(nk_ux7_reason_info(2)->action_is_button);
    TEST_ASSERT_FALSE(nk_ux7_reason_info(3)->action_is_button);
    TEST_ASSERT_TRUE(nk_ux7_reason_info(4)->action_is_button);
    TEST_ASSERT_FALSE(nk_ux7_reason_info(5)->action_is_button);
    TEST_ASSERT_EQUAL_STRING("", nk_ux7_reason_info(6)->next_text);
    TEST_ASSERT_TRUE(nk_ux7_reason_info(7)->action_is_button);
    TEST_ASSERT_EQUAL_STRING("", nk_ux7_reason_info(8)->next_text);
    TEST_ASSERT_FALSE(nk_ux7_reason_info(9)->action_is_button);
    TEST_ASSERT_FALSE(nk_ux7_reason_info(10)->action_is_button);
    TEST_ASSERT_TRUE(nk_ux7_reason_info(11)->action_is_button);

    /* AI-2 3.2：理由が複数あるときの優先順（INSUFFICIENT は Q07 → Q05 → Q06） */
    TEST_ASSERT_EQUAL_INT(7, nk_ux7_pick_primary_reason(NK_UX7_INSUFFICIENT, NK_ANALYSIS_Q05 |
                                                                                 NK_ANALYSIS_Q06 |
                                                                                 NK_ANALYSIS_Q07));
    TEST_ASSERT_EQUAL_INT(
        5, nk_ux7_pick_primary_reason(NK_UX7_INSUFFICIENT, NK_ANALYSIS_Q05 | NK_ANALYSIS_Q06));
    TEST_ASSERT_EQUAL_INT(6, nk_ux7_pick_primary_reason(NK_UX7_INSUFFICIENT, NK_ANALYSIS_Q06));
    TEST_ASSERT_EQUAL_INT(
        2, nk_ux7_pick_primary_reason(NK_UX7_FAILED, NK_ANALYSIS_Q02 | NK_ANALYSIS_Q03));
    TEST_ASSERT_EQUAL_INT(3, nk_ux7_pick_primary_reason(NK_UX7_FAILED, NK_ANALYSIS_Q03));
    TEST_ASSERT_EQUAL_INT(11, nk_ux7_pick_primary_reason(NK_UX7_ANALYSIS_FAILED, NK_ANALYSIS_Q11));

    /* Q04 の SERVICE_KILLED 出し分け（AI-2 3 章注記） */
    char q04_buf[128];
    nk_ux7_format_q04("3:10", "4:40", true, q04_buf, sizeof(q04_buf));
    TEST_ASSERT_EQUAL_STRING("3:10〜4:40 は計測できていません（アプリが停止しました）", q04_buf);
    nk_ux7_format_q04("3:10", "4:40", false, q04_buf, sizeof(q04_buf));
    TEST_ASSERT_EQUAL_STRING("3:10〜4:40 は計測できていません", q04_buf);

    /* UX-8 6 章 / AI-5 6 章：禁止語が含まれないこと */
    static const char *const k_forbidden[] = {"悪い", "ダメ", "だめ",   "睡眠不足", "異常",
                                              "危険", "病気", "必ず",   "確実",     "原因",
                                              "せい", "べき", "不眠症", "無呼吸"};
    for (int q = 1; q <= 11; q++) {
        const nk_ai2_reason_info *ri = nk_ux7_reason_info(q);
        for (size_t f = 0; f < sizeof(k_forbidden) / sizeof(k_forbidden[0]); f++) {
            TEST_ASSERT_NULL(strstr(ri->message, k_forbidden[f]));
            TEST_ASSERT_NULL(strstr(ri->next_text, k_forbidden[f]));
        }
    }
}

static void test_banner_priority_single_banner_per_screen(void) {
    /* 複数状態が同時に発生しても、画面ごとに最優先の 1 つだけ選ばれる */
    nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_ANALYZING);
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_ANALYZING, (int)nk_app_state_select_banner(NK_UI_HOME));

    nk_app_state_set_auto_paused(true, "カーテンにつながりません");
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_AUTO_PAUSED, (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_AUTO_PAUSED, (int)nk_app_state_select_banner(NK_UI_BEDROOM));

    nk_app_state_set_permissions(true, true, false, true);
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_PERM_EXACT_ALARM,
                          (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_PERM_EXACT_ALARM,
                          (int)nk_app_state_select_banner(NK_UI_BEDROOM));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_PERM_EXACT_ALARM,
                          (int)nk_app_state_select_banner(NK_UI_ALARM_SETTINGS));

    nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_FAILED);
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_ANALYSIS_FAILED, (int)nk_app_state_select_banner(NK_UI_HOME));

    nk_app_state_mark_tracking_interrupted("3:10〜4:40");
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_TRACKING_INTERRUPTED,
                          (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_TRACKING_INTERRUPTED,
                          (int)nk_app_state_select_banner(NK_UI_TRACKING));
    /* アラーム設定・寝室では許可の帯が最優先 */
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_PERM_EXACT_ALARM,
                          (int)nk_app_state_select_banner(NK_UI_ALARM_SETTINGS));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_PERM_EXACT_ALARM,
                          (int)nk_app_state_select_banner(NK_UI_BEDROOM));
}

static void test_failure_persists_until_resolved_or_acknowledged(void) {
    nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_FAILED);
    TEST_ASSERT_TRUE(nk_app_state_has_unacknowledged_failure());

    /* タブ遷移・再描画しても失敗表示は消えない（トーストだけで済ませない） */
    nk_ui_open(NK_UI_RECORD_DAY);
    lv_refr_now(s_disp);
    nk_ui_open(NK_UI_SETTINGS);
    lv_refr_now(s_disp);
    nk_ui_open(NK_UI_HOME);
    lv_refr_now(s_disp);
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_ANALYSIS_FAILED, (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_TRUE(nk_app_state_has_unacknowledged_failure());

    /* 再実行が再度失敗しても失敗表示は残る */
    nk_app_state_set_analysis_force_fail(true);
    nk_app_state_retry_analysis_sync();
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_ANALYSIS_FAILED, (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_TRUE(nk_app_state_has_unacknowledged_failure());

    /* 再実行が成功して初めて失敗表示が解除される */
    nk_app_state_set_analysis_force_fail(false);
    nk_app_state_retry_analysis_sync();
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_NONE, (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_FALSE(nk_app_state_has_unacknowledged_failure());
}

static void test_measurement_interruption_db_recovery_and_resume(void) {
    const char *key = "ux7_recovery_test_key";
    TEST_ASSERT_EQUAL_INT(0, nk_db_open(":memory:", key, (int)strlen(key)));
    nk_data *db = nk_db_get_data();
    TEST_ASSERT_NOT_NULL(db);

    int64_t now_ms = nk_app_state_now_ms();
    int64_t sid = 0;
    nk_session_record rec = {
        .start_ms = now_ms - INT64_C(300000),
        .tz_min = 540,
        .target_sleep_min = 420,
        .app_ver = "0.1.0",
        .algo_ver = "0.1.0",
    };
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_session_start(db, &rec, &sid));

    nk_epoch_record ep = {0};
    ep.session_id = sid;
    ep.idx = 0;
    ep.acc_cov = 0.99;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_data_epoch_insert(db, &ep));

    uint32_t before_cnt = nk_events_push_count(NK_EVENT_TRACKING_STATE);
    TEST_ASSERT_TRUE(nk_app_state_check_interrupted_db(db));
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_TRACKING_INTERRUPTED,
                          (int)nk_app_state_select_banner(NK_UI_HOME));
    TEST_ASSERT_TRUE(nk_events_push_count(NK_EVENT_TRACKING_STATE) > before_cnt);

    /* 再開すると中断帯が消えて計測中へ移る */
    nk_app_state_resume_tracking();
    nk_app_state_snapshot snap;
    nk_app_state_get(&snap);
    TEST_ASSERT_EQUAL_INT((int)NK_TRACK_RUNNING, (int)snap.tracking);
    TEST_ASSERT_FALSE(snap.tracking_interrupted_sticky);
    TEST_ASSERT_EQUAL_INT((int)NK_UX7_NONE, (int)nk_app_state_select_banner(NK_UI_TRACKING));

    nk_db_close();
}

static void test_battery_low_notice_and_virtual_clock_fast_forward(void) {
    nk_app_state_set_battery_override(true, 15, false);
    nk_app_state_snapshot snap;
    nk_app_state_get(&snap);
    TEST_ASSERT_TRUE(snap.battery_low_warning);
    TEST_ASSERT_EQUAL_INT(15, snap.battery_pct);

    nk_ui_open(NK_UI_NIGHT);
    lv_refr_now(s_disp);

    /* 充電中または 20% 以上では警告なし */
    nk_app_state_set_battery_override(true, 15, true);
    nk_app_state_get(&snap);
    TEST_ASSERT_FALSE(snap.battery_low_warning);

    nk_app_state_set_battery_override(true, 20, false);
    nk_app_state_get(&snap);
    TEST_ASSERT_FALSE(snap.battery_low_warning);

    /* 時刻早送り：計測経過時間と仮想時計が進み、リセットで戻る */
    nk_app_state_reset_clock();
    nk_app_state_start_tracking();
    int64_t t0 = nk_app_state_now_ms();
    nk_app_state_fast_forward_ms(130 * INT64_C(60000));
    int64_t t1 = nk_app_state_now_ms();
    TEST_ASSERT_TRUE((t1 - t0) >= 129 * INT64_C(60000));
    TEST_ASSERT_TRUE(nk_app_state_tracking_elapsed_min() >= 130);

    nk_ui_open(NK_UI_TRACKING);
    lv_refr_now(s_disp);

    nk_app_state_reset_clock();
    nk_app_state_get(&snap);
    TEST_ASSERT_EQUAL_INT64(0, snap.time_offset_ms);
}

static void test_sdl_push_event_delivery_to_ui(void) {
    TEST_ASSERT_NOT_EQUAL(0U, nk_events_init());

    /* 前のテストで積まれたイベントを空にしてから対象イベントを検証する */
    SDL_Event drain;
    while (SDL_PollEvent(&drain)) {
    }

    TEST_ASSERT_TRUE(nk_events_push(NK_EVENT_ANALYSIS_STATE, (int32_t)NK_ANALYSIS_RUN_FAILED, 11));

    bool received = false;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        nk_event_kind kind = NK_EVENT_STATE_NONE;
        int32_t code = 0;
        intptr_t data = 0;
        if (nk_events_decode(&ev, &kind, &code, &data)) {
            TEST_ASSERT_EQUAL_INT((int)NK_EVENT_ANALYSIS_STATE, (int)kind);
            TEST_ASSERT_EQUAL_INT((int)NK_ANALYSIS_RUN_FAILED, code);
            TEST_ASSERT_EQUAL_INT(11, (int)data);
            TEST_ASSERT_TRUE(nk_ui_handle_sdl_event(&ev));
            received = true;
        }
    }
    TEST_ASSERT_TRUE(received);
}

static void test_curtain_failure_and_unconfirmed_never_show_success(void) {
    /* 未接続状態でホームの「開ける」を押しても決して「開けました」にならない */
    nk_curtain_deinit();
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_curtain_init());
    nk_ui_store_operate_curtain(true);
    SDL_Delay(50);

    nk_curtain_snapshot csnap;
    nk_app_state_effective_curtain(&csnap);
    TEST_ASSERT_NOT_EQUAL(NK_CURTAIN_OP_CONFIRMED, csnap.op_state);
    TEST_ASSERT_NULL(strstr(csnap.status_message, "開けました"));
    TEST_ASSERT_NULL(strstr(csnap.status_message, "確認済み"));
    TEST_ASSERT_NULL(strstr(csnap.status_message, "成功"));

    /* デバッグ失敗（全 4 理由）・未確認・オフライン・認証エラーでも「成功」文言が出ない */
    static const nk_curtain_api_error k_errs[4] = {
        NK_CURTAIN_API_ERR_NETWORK, NK_CURTAIN_API_ERR_AUTH, NK_CURTAIN_API_ERR_DEVICE,
        NK_CURTAIN_API_ERR_RATE_LIMIT};
    for (int i = 0; i < 4; i++) {
        nk_app_state_set_debug_curtain_error(k_errs[i]);
        nk_app_state_set_debug_state(NK_UX7_CURTAIN_FAILED);
        nk_app_state_effective_curtain(&csnap);
        TEST_ASSERT_EQUAL_INT(NK_CURTAIN_OP_FAILED, csnap.op_state);
        TEST_ASSERT_NULL(strstr(csnap.status_message, "開けました"));
        TEST_ASSERT_NULL(strstr(csnap.status_message, "確認済み"));
        TEST_ASSERT_NULL(strstr(csnap.status_message, "成功"));
        nk_ui_open(NK_UI_BEDROOM);
        lv_refr_now(s_disp);
    }

    nk_app_state_set_debug_state(NK_UX7_CURTAIN_UNCONFIRMED);
    nk_app_state_effective_curtain(&csnap);
    TEST_ASSERT_EQUAL_INT(NK_CURTAIN_OP_UNCONFIRMED, csnap.op_state);
    TEST_ASSERT_NULL(strstr(csnap.status_message, "開けました"));
    TEST_ASSERT_NULL(strstr(csnap.status_message, "確認済み"));
    TEST_ASSERT_NULL(strstr(csnap.status_message, "成功"));
    nk_ui_open(NK_UI_BEDROOM);
    lv_refr_now(s_disp);

    nk_curtain_deinit();
}

static void test_navigation_for_new_screens(void) {
    /* NT-02 計測中は誤操作防止のため戻るボタンで閉じない（UX-2 4 章） */
    nk_ui_open(NK_UI_TRACKING);
    TEST_ASSERT_FALSE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT((int)NK_UI_TRACKING, (int)nk_ui_current());

    /* アラーム設定 → 睡眠モードへ戻る */
    nk_ui_open(NK_UI_ALARM_SETTINGS);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT((int)NK_UI_NIGHT, (int)nk_ui_current());

    /* デバッグ設定 → 設定へ戻る */
    nk_ui_open(NK_UI_DEBUG);
    TEST_ASSERT_TRUE(nk_ui_back());
    TEST_ASSERT_EQUAL_INT((int)NK_UI_SETTINGS, (int)nk_ui_current());

    /* 欠損理由・置き方確認・自動モード直し方モーダルが落ちずに開閉できる */
    nk_open_gap_reasons_modal(nk_ui_store_get(4));
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_disp);
    nk_modal_close();

    nk_open_placement_check_modal();
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_disp);
    nk_modal_close();

    nk_open_auto_pause_guide_modal("カーテンにつながりません");
    TEST_ASSERT_TRUE(nk_modal_is_open());
    lv_refr_now(s_disp);
    nk_modal_close();
}

int main(void) {
    if (!SDL_Init(SDL_INIT_EVENTS)) {
        return 1;
    }
    lv_init();
    s_disp = lv_display_create(W, H);
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(s_disp, s_fb, NULL, sizeof(s_fb), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_disp, flush_cb);
    nk_theme_init(NULL, 0, NULL, 0);
    nk_ui_init();

    UNITY_BEGIN();
    RUN_TEST(test_all_24_ux7_states_metadata_and_render);
    RUN_TEST(test_ai2_reason_codes_match_spec_and_no_forbidden_words);
    RUN_TEST(test_banner_priority_single_banner_per_screen);
    RUN_TEST(test_failure_persists_until_resolved_or_acknowledged);
    RUN_TEST(test_measurement_interruption_db_recovery_and_resume);
    RUN_TEST(test_battery_low_notice_and_virtual_clock_fast_forward);
    RUN_TEST(test_sdl_push_event_delivery_to_ui);
    RUN_TEST(test_curtain_failure_and_unconfirmed_never_show_success);
    RUN_TEST(test_navigation_for_new_screens);
    int failures = UNITY_END();

    nk_ui_deinit();
    nk_theme_deinit();
    lv_deinit();
    SDL_Quit();
    return failures;
}
