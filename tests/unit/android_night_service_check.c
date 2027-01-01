#include "android_bridge.h"
#include "android_night_service.h"
#include "unity.h"

#include <SDL3/SDL_main.h>

static unsigned int s_flags;
static int s_starts;
static int s_stops;
static nk_result s_result;

// JNIの代わりに、要求されたフラグと回数を記録する。
nk_result nk_android_bridge_night_start_raw(unsigned int flags, const char *title,
                                            const char *body) {
    (void)title;
    (void)body;

    s_flags = flags;
    ++s_starts;

    return s_result;
}

// 実際のサービスは止めず、停止要求だけを記録する。
nk_result nk_android_bridge_night_stop_raw(void) {
    ++s_stops;
    return s_result;
}

// 毎回、利用状態と偽の呼び出し結果を初期値へ戻す。
void setUp(void) {
    nk_android_night_service_reset_for_test();

    s_flags = 0;
    s_starts = 0;
    s_stops = 0;
    s_result = NK_OK;
}

// このテストでは実機や音声デバイスを作らない。
void tearDown(void) {
}

// 音声だけならPLAYBACKを使い、最後の利用が終わったら停止する。
static void test_playback_alone(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());
    TEST_ASSERT_EQUAL_UINT(NK_ANDROID_NIGHT_PLAYBACK, s_flags);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());
    TEST_ASSERT_EQUAL_INT(1, s_starts);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_stop());
    TEST_ASSERT_EQUAL_INT(1, s_stops);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_stop());
    TEST_ASSERT_EQUAL_INT(1, s_stops);
}

// 音声から計測を追加しても、音声停止後に計測を残す。
static void test_measurement_survives_audio_stop(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_start(NK_ANDROID_NIGHT_MIC, "t", "b"));
    TEST_ASSERT_EQUAL_UINT(3, s_flags);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_stop());
    TEST_ASSERT_EQUAL_UINT(NK_ANDROID_NIGHT_MIC, s_flags);
    TEST_ASSERT_EQUAL_INT(0, s_stops);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_stop_now());
    TEST_ASSERT_EQUAL_INT(1, s_stops);
}

// 計測の保存完了では、再生中の音声を残す。
static void test_audio_survives_measurement_finish(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_start(0, "t", "b"));
    TEST_ASSERT_EQUAL_UINT(0, s_flags);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());
    TEST_ASSERT_EQUAL_UINT(NK_ANDROID_NIGHT_PLAYBACK, s_flags);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_stop_now());
    TEST_ASSERT_EQUAL_UINT(NK_ANDROID_NIGHT_PLAYBACK, s_flags);
    TEST_ASSERT_EQUAL_INT(0, s_stops);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_stop());
    TEST_ASSERT_EQUAL_INT(1, s_stops);
}

// 開始失敗では利用者を追加せず、その後の再試行を妨げない。
static void test_start_failure_does_not_claim_service(void) {
    s_result = NK_ERROR_IO;

    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_bridge_playback_start());

    s_result = NK_OK;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_start(0, "t", "b"));
    TEST_ASSERT_EQUAL_UINT(0, s_flags);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_stop_now());
    TEST_ASSERT_EQUAL_INT(1, s_stops);
}

// 利用終了時の失敗は、間隔を空けて再試行する。
static void test_failed_release_retries(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());

    s_result = NK_ERROR_IO;

    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_bridge_playback_stop());
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_bridge_night_update(100000));

    int calls = s_stops;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_update(100999));
    TEST_ASSERT_EQUAL_INT(calls, s_stops);

    s_result = NK_OK;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_update(101000));
    TEST_ASSERT_EQUAL_INT(calls + 1, s_stops);
}

// サービスが失われたら停止を要求し、勝手に再起動しない。
static void test_service_loss_does_not_restart(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_start(0, "t", "b"));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());

    nk_android_bridge_night_observe(NK_ANDROID_NIGHT_FAILED);

    TEST_ASSERT_TRUE(nk_android_bridge_take_playback_stop());
    TEST_ASSERT_FALSE(nk_android_bridge_take_playback_stop());

    int starts = s_starts;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_stop());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_stop_now());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_night_update(1000));

    TEST_ASSERT_EQUAL_INT(starts, s_starts);
}

// 音の有無を共有し、再生終了時には必ず消す。
static void test_audible_state(void) {
    nk_android_bridge_set_sound_audible(true);
    TEST_ASSERT_FALSE(nk_android_bridge_sound_audible());

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_start());

    nk_android_bridge_set_sound_audible(true);
    TEST_ASSERT_TRUE(nk_android_bridge_sound_audible());

    nk_android_bridge_set_sound_audible(false);
    TEST_ASSERT_FALSE(nk_android_bridge_sound_audible());

    nk_android_bridge_set_sound_audible(true);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_bridge_playback_stop());
    TEST_ASSERT_FALSE(nk_android_bridge_sound_audible());
}

// 不正な引数ではAndroidへの要求を出さない。
static void test_invalid_input(void) {
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_bridge_night_start(4, "t", "b"));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_bridge_night_start(0, NULL, "b"));
    TEST_ASSERT_EQUAL_INT(0, s_starts);
}

// JNIを置き換え、サービス利用者の組み合わせを確認する。
int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    UNITY_BEGIN();
    RUN_TEST(test_playback_alone);
    RUN_TEST(test_measurement_survives_audio_stop);
    RUN_TEST(test_audio_survives_measurement_finish);
    RUN_TEST(test_start_failure_does_not_claim_service);
    RUN_TEST(test_failed_release_retries);
    RUN_TEST(test_service_loss_does_not_restart);
    RUN_TEST(test_audible_state);
    RUN_TEST(test_invalid_input);

    return UNITY_END();
}
