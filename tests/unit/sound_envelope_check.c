#include "sound_envelope.h"
#include "unity.h"

#include <stddef.h>

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

// 15分後から10秒かけて小さくなり、期限ちょうどで終了することを確認する。
static void test_fifteen_minutes_then_ten_second_fade(void) {
    nk_sound_envelope envelope;
    nk_sound_envelope_value value;
    TEST_ASSERT_TRUE(nk_sound_envelope_init(&envelope, 500, 900000));
    TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, 900499, &value));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, value.gain);
    TEST_ASSERT_FALSE(value.fading);
    TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, 900500, &value));
    TEST_ASSERT_TRUE(value.fading);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, value.gain);
    TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, 905500, &value));
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.5f, value.gain);
    TEST_ASSERT_FALSE(value.finished);
    TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, 910500, &value));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, value.gain);
    TEST_ASSERT_TRUE(value.finished);
}

// 時間制限なしでは、長時間経っても音量倍率を保つ。
static void test_unlimited_timer_never_fades(void) {
    nk_sound_envelope envelope;
    nk_sound_envelope_value value;
    TEST_ASSERT_TRUE(nk_sound_envelope_init(&envelope, 500, 0));
    TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, UINT64_MAX, &value));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, value.gain);
    TEST_ASSERT_FALSE(value.fading);
    TEST_ASSERT_FALSE(value.finished);
}

// 不正な入力や時計の逆行で、元のタイマーや出力を変更しない。
static void test_invalid_arguments_preserve_values(void) {
    nk_sound_envelope envelope;
    nk_sound_envelope empty = {0};
    nk_sound_envelope_value marker = {.gain = 0.75f};
    TEST_ASSERT_TRUE(nk_sound_envelope_init(&envelope, 500, 1000));
    TEST_ASSERT_FALSE(nk_sound_envelope_init(NULL, 0, 1000));
    TEST_ASSERT_FALSE(nk_sound_envelope_init(&envelope, 0, UINT64_MAX));
    TEST_ASSERT_EQUAL_UINT64(500, envelope.started_ms);
    TEST_ASSERT_FALSE(nk_sound_envelope_read(&empty, 500, &marker));
    TEST_ASSERT_FALSE(nk_sound_envelope_read(&envelope, 499, &marker));
    TEST_ASSERT_FALSE(nk_sound_envelope_read(NULL, 500, &marker));
    TEST_ASSERT_FALSE(nk_sound_envelope_read(&envelope, 500, NULL));
    TEST_ASSERT_EQUAL_FLOAT(0.75f, marker.gain);
}

// 加算できる最大値までを許可し、1ミリ秒でも桁あふれする場合は拒否する。
static void test_deadline_overflow_is_rejected(void) {
    nk_sound_envelope envelope;
    nk_sound_envelope_value value;
    TEST_ASSERT_TRUE(nk_sound_envelope_init(&envelope, UINT64_MAX - 15000, 5000));
    TEST_ASSERT_FALSE(nk_sound_envelope_init(&envelope, UINT64_MAX - 14999, 5000));
    TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, UINT64_MAX, &value));
    TEST_ASSERT_TRUE(value.finished);
}

// フェードの倍率が増えたり、0～1の範囲を外れたりしないことを確認する。
static void test_fade_gain_is_monotonic(void) {
    nk_sound_envelope envelope;
    nk_sound_envelope_value value;
    TEST_ASSERT_TRUE(nk_sound_envelope_init(&envelope, 0, 1000));
    float previous = 1.0f;
    for (uint64_t now_ms = 1000; now_ms <= 11000; now_ms += 100) {
        TEST_ASSERT_TRUE(nk_sound_envelope_read(&envelope, now_ms, &value));
        TEST_ASSERT_TRUE(value.gain >= 0.0f && value.gain <= previous);
        previous = value.gain;
    }
}

// 音声デバイスを使わずに、タイマー境界とフェードを検証する。
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_fifteen_minutes_then_ten_second_fade);
    RUN_TEST(test_unlimited_timer_never_fades);
    RUN_TEST(test_invalid_arguments_preserve_values);
    RUN_TEST(test_deadline_overflow_is_rejected);
    RUN_TEST(test_fade_gain_is_monotonic);
    return UNITY_END();
}
