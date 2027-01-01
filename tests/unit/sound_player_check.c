#include "sound_player.h"
#include "unity.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <math.h>

static nk_sound_player *s_player;

void setUp(void);
void tearDown(void);

// 実際のスピーカーを使わず、SDLのダミー音声デバイスを選ぶ。
void setUp(void) {
    s_player = NULL;
    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
}

// テストに失敗した場合も、ストリームと音声機能の参照を解放する。
void tearDown(void) {
    nk_sound_player_destroy(s_player);
    s_player = NULL;
}

// 実際のSDLコールバックが音声を渡すまで、最大1秒だけ待つ。
static nk_sound_player_state wait_for_audio(void) {
    nk_sound_player_state state;
    uint64_t limit_ms = SDL_GetTicks() + 1000;
    do {
        TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
        SDL_Delay(5);
    } while (state.generated_frames == 0 && !state.failed && SDL_GetTicks() < limit_ms);
    TEST_ASSERT_FALSE(state.failed);
    TEST_ASSERT_TRUE(state.generated_frames > 0);
    return state;
}

// 作成直後は停止中で、破棄後は音声機能の参照が残らない。
static void test_create_and_destroy_balance_audio_reference(void) {
    s_player = nk_sound_player_create();
    TEST_ASSERT_NOT_NULL(s_player);
    nk_sound_player_state state;
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_FALSE(state.playing);
    TEST_ASSERT_FALSE(state.failed);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.35f, state.volume);
    nk_sound_player_destroy(s_player);
    s_player = NULL;
    TEST_ASSERT_EQUAL_UINT32(0, SDL_WasInit(SDL_INIT_AUDIO));
}

// 3種類とも、SDLの音声コールバックへデータを供給できる。
static void test_all_noise_sources_deliver_audio(void) {
    s_player = nk_sound_player_create();
    TEST_ASSERT_NOT_NULL(s_player);
    for (int kind = NK_SOUND_NOISE_WHITE; kind <= NK_SOUND_NOISE_BROWN; ++kind) {
        TEST_ASSERT_TRUE(nk_sound_player_play_noise(s_player, (nk_sound_noise_kind)kind, 42, 0));
        nk_sound_player_state state = wait_for_audio();
        TEST_ASSERT_TRUE(state.playing);
        TEST_ASSERT_EQUAL_INT(kind, state.kind);
    }
}

// 音量0も再生状態を保ち、不正な音量では設定を変更しない。
static void test_volume_and_manual_stop(void) {
    s_player = nk_sound_player_create();
    TEST_ASSERT_NOT_NULL(s_player);
    TEST_ASSERT_TRUE(nk_sound_player_play_noise(s_player, NK_SOUND_NOISE_WHITE, 42, 0));
    TEST_ASSERT_TRUE(nk_sound_player_set_volume(s_player, 0.0f));
    nk_sound_player_state state;
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_TRUE(state.playing);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, state.effective_gain);
    TEST_ASSERT_TRUE(nk_sound_player_set_volume(s_player, 1.0f));
    TEST_ASSERT_FALSE(nk_sound_player_set_volume(s_player, -0.1f));
    TEST_ASSERT_FALSE(nk_sound_player_set_volume(s_player, 1.1f));
    TEST_ASSERT_FALSE(nk_sound_player_set_volume(s_player, NAN));
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, state.volume);
    TEST_ASSERT_TRUE(nk_sound_player_stop(s_player));
    TEST_ASSERT_TRUE(nk_sound_player_stop(s_player));
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_FALSE(state.playing);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, state.effective_gain);
}

// 短いタイマーでフェード開始を確認する。10秒の境界は純粋Cテストで検証する。
static void test_timer_enters_fade(void) {
    s_player = nk_sound_player_create();
    TEST_ASSERT_NOT_NULL(s_player);
    TEST_ASSERT_TRUE(nk_sound_player_play_noise(s_player, NK_SOUND_NOISE_BROWN, 42, 1));
    SDL_Delay(30);
    nk_sound_player_state state;
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_TRUE(state.playing);
    TEST_ASSERT_TRUE(state.fading);
    TEST_ASSERT_TRUE(state.effective_gain > 0.0f && state.effective_gain < state.volume);
}

// 不正な再生要求は、現在再生している音源を変更しない。
static void test_bad_requests_preserve_current_playback(void) {
    s_player = nk_sound_player_create();
    TEST_ASSERT_NOT_NULL(s_player);
    TEST_ASSERT_TRUE(nk_sound_player_play_noise(s_player, NK_SOUND_NOISE_PINK, 42, 0));
    TEST_ASSERT_FALSE(nk_sound_player_play_noise(s_player, (nk_sound_noise_kind)99, 42, 0));
    TEST_ASSERT_FALSE(nk_sound_player_play_noise(s_player, NK_SOUND_NOISE_WHITE, 42, UINT64_MAX));
    TEST_ASSERT_FALSE(nk_sound_player_play_noise(NULL, NK_SOUND_NOISE_WHITE, 42, 0));
    TEST_ASSERT_FALSE(nk_sound_player_stop(NULL));
    TEST_ASSERT_FALSE(nk_sound_player_update(s_player, NULL));
    nk_sound_player_state state;
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_TRUE(state.playing);
    TEST_ASSERT_EQUAL_INT(NK_SOUND_NOISE_PINK, state.kind);
}

// 音声デバイスを開けない場合は、失敗を呼び出し側へ返す。
static void test_audio_initialization_failure_is_reported(void) {
    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "nk-missing-driver"));
    s_player = nk_sound_player_create();
    TEST_ASSERT_NULL(s_player);
    TEST_ASSERT_EQUAL_UINT32(0, SDL_WasInit(SDL_INIT_AUDIO));
}

// SDL用の起動引数を受け取り、再生機能のテストを実行する。
int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    UNITY_BEGIN();
    RUN_TEST(test_create_and_destroy_balance_audio_reference);
    RUN_TEST(test_all_noise_sources_deliver_audio);
    RUN_TEST(test_volume_and_manual_stop);
    RUN_TEST(test_timer_enters_fade);
    RUN_TEST(test_bad_requests_preserve_current_playback);
    RUN_TEST(test_audio_initialization_failure_is_reported);
    return UNITY_END();
}
