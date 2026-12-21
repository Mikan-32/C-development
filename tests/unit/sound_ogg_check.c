#include "sound_ogg.h"
#include "sound_player.h"
#include "unity.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <math.h>

static nk_sound_ogg *s_ogg;
static nk_sound_player *s_player;

void setUp(void);
void tearDown(void);

// スピーカーを使わずに、SDLのダミー音声デバイスで検証する。
void setUp(void) {
    s_ogg = NULL;
    s_player = NULL;
    TEST_ASSERT_TRUE(SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"));
}

// 検証が途中で失敗した場合も、デコーダーと音声デバイスを解放する。
void tearDown(void) {
    nk_sound_ogg_close(s_ogg);
    nk_sound_player_destroy(s_player);
    s_ogg = NULL;
    s_player = NULL;
}

// 全4音源を最後まで復号し、終端の直後に先頭と同じ音声が返ることを確認する。
static void test_assets_decode_and_loop(void) {
    const char *paths[] = {"assets/sounds/rain.ogg", "assets/sounds/waves.ogg",
                           "assets/sounds/river.ogg", "assets/sounds/music.ogg"};

    for (int source = 0; source < 4; ++source) {
        s_ogg = nk_sound_ogg_open(paths[source]);
        TEST_ASSERT_NOT_NULL(s_ogg);

        nk_sound_ogg_format format = nk_sound_ogg_get_format(s_ogg);
        TEST_ASSERT_EQUAL_INT(44100, format.sample_rate);
        TEST_ASSERT_EQUAL_INT(2, format.channels);
        TEST_ASSERT_TRUE(format.frames >= 44100U * 30U);
        TEST_ASSERT_TRUE(format.frames <= 44100U * 60U);

        float first[1024];
        float block[1024];

        TEST_ASSERT_TRUE(nk_sound_ogg_read_loop(s_ogg, first, 512));

        uint32_t remaining = format.frames - 512;

        while (remaining != 0) {
            uint32_t count = remaining < 512 ? remaining : 512;
            TEST_ASSERT_TRUE(nk_sound_ogg_read_loop(s_ogg, block, count));
            remaining -= count;
        }

        TEST_ASSERT_TRUE(nk_sound_ogg_read_loop(s_ogg, block, 512));
        TEST_ASSERT_EQUAL_FLOAT_ARRAY(first, block, 1024);

        for (int i = 0; i < 1024; ++i) {
            TEST_ASSERT_TRUE(isfinite(block[i]));
            TEST_ASSERT_FLOAT_WITHIN(2.0f, 0.0f, block[i]);
        }

        nk_sound_ogg_close(s_ogg);
        s_ogg = NULL;
    }
}

// 不正なファイルや引数を拒否し、解放処理はNULLでも呼べることを確認する。
static void test_invalid_file_and_arguments(void) {
    TEST_ASSERT_NULL(nk_sound_ogg_open(NULL));
    TEST_ASSERT_NULL(nk_sound_ogg_open(""));
    TEST_ASSERT_NULL(nk_sound_ogg_open("assets/sounds/not-present.ogg"));

    const char *path = "build/sound-invalid-test.tmp";
    TEST_ASSERT_TRUE(SDL_SaveFile(path, "not an Ogg", 10));

    s_ogg = nk_sound_ogg_open(path);
    (void)SDL_RemovePath(path);
    TEST_ASSERT_NULL(s_ogg);

    float samples[2];
    TEST_ASSERT_FALSE(nk_sound_ogg_read_loop(NULL, samples, 1));
    nk_sound_ogg_close(NULL);
}

// 実際のSDLコールバックでOggを再生し、切り替えと読み込み失敗時の保護を確認する。
static void test_player_switches_and_preserves_on_bad_file(void) {
    s_player = nk_sound_player_create();
    TEST_ASSERT_NOT_NULL(s_player);

    TEST_ASSERT_TRUE(nk_sound_player_play_ogg(s_player, "assets/sounds/rain.ogg", 0));

    uint64_t limit_ms = SDL_GetTicks() + 1000;
    nk_sound_player_state state;

    do {
        SDL_Delay(5);
        TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    } while (state.generated_frames == 0 && !state.failed && SDL_GetTicks() < limit_ms);

    TEST_ASSERT_TRUE(state.generated_frames > 0);
    TEST_ASSERT_TRUE(state.file_source);
    TEST_ASSERT_FALSE(state.failed);

    TEST_ASSERT_FALSE(nk_sound_player_play_ogg(s_player, "assets/sounds/not-present.ogg", 0));

    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_TRUE(state.playing);
    TEST_ASSERT_TRUE(state.file_source);

    TEST_ASSERT_TRUE(nk_sound_player_play_noise(s_player, NK_SOUND_NOISE_WHITE, 42, 0));

    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_FALSE(state.file_source);

    TEST_ASSERT_TRUE(nk_sound_player_play_ogg(s_player, "assets/sounds/music.ogg", 1));

    SDL_Delay(30);
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_TRUE(state.file_source);
    TEST_ASSERT_TRUE(state.fading);

    TEST_ASSERT_TRUE(nk_sound_player_stop(s_player));
    TEST_ASSERT_TRUE(nk_sound_player_update(s_player, &state));
    TEST_ASSERT_FALSE(state.playing);
}

// 実際の音源とSDLを使い、繰り返し再生・切り替え・失敗時の保護を確認する。
int main(int argc, char *argv[]) {
    (void)argc;
    (void)argv;

    UNITY_BEGIN();
    RUN_TEST(test_assets_decode_and_loop);
    RUN_TEST(test_invalid_file_and_arguments);
    RUN_TEST(test_player_switches_and_preserves_on_bad_file);
    return UNITY_END();
}
