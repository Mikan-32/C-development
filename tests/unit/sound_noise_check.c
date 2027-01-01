#include "sound_noise.h"
#include "unity.h"

#include <math.h>

void setUp(void);
void tearDown(void);

// 各テストで生成状態を作るため、共通の初期化は不要。
void setUp(void) {
}

// 動的なメモリーを使わないため、共通の後片付けは不要。
void tearDown(void) {
}

// 不正な引数や空の出力で、生成状態を途中まで変更しないことを確認する。
static void test_invalid_arguments_preserve_sequence(void) {
    nk_sound_noise noise;
    TEST_ASSERT_TRUE(nk_sound_noise_init(&noise, NK_SOUND_NOISE_WHITE, 42));
    nk_sound_noise original = noise;
    float actual[16];
    float expected[16];

    TEST_ASSERT_FALSE(nk_sound_noise_init(NULL, NK_SOUND_NOISE_WHITE, 42));
    TEST_ASSERT_FALSE(nk_sound_noise_init(&noise, (nk_sound_noise_kind)99, 42));
    TEST_ASSERT_FALSE(nk_sound_noise_fill(NULL, actual, 16));
    TEST_ASSERT_FALSE(nk_sound_noise_fill(&noise, NULL, 16));
    TEST_ASSERT_TRUE(nk_sound_noise_fill(&noise, NULL, 0));
    TEST_ASSERT_TRUE(nk_sound_noise_fill(&noise, actual, 16));
    TEST_ASSERT_TRUE(nk_sound_noise_fill(&original, expected, 16));
    TEST_ASSERT_EQUAL_FLOAT_ARRAY(expected, actual, 16);
}

// 初期化していない生成器では、出力領域を書き換えないことを確認する。
static void test_uninitialized_generator_is_rejected(void) {
    nk_sound_noise noise = {0};
    float sample = 123.0f;
    TEST_ASSERT_FALSE(nk_sound_noise_fill(&noise, &sample, 1));
    TEST_ASSERT_EQUAL_FLOAT(123.0f, sample);
}

// 同じ種類と開始値なら、同じ音声データを再現できることを確認する。
static void test_same_seed_reproduces_samples(void) {
    for (int kind = NK_SOUND_NOISE_WHITE; kind <= NK_SOUND_NOISE_BROWN; ++kind) {
        nk_sound_noise first;
        nk_sound_noise second;
        float first_samples[256];
        float second_samples[256];
        TEST_ASSERT_TRUE(nk_sound_noise_init(&first, (nk_sound_noise_kind)kind, 42));
        TEST_ASSERT_TRUE(nk_sound_noise_init(&second, (nk_sound_noise_kind)kind, 42));
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&first, first_samples, 256));
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&second, second_samples, 256));
        TEST_ASSERT_EQUAL_FLOAT_ARRAY(first_samples, second_samples, 256);
    }
}

// 音声を分割して要求しても、まとめて要求した場合と同じ続きになる。
static void test_chunk_boundaries_do_not_reset_noise(void) {
    for (int kind = NK_SOUND_NOISE_WHITE; kind <= NK_SOUND_NOISE_BROWN; ++kind) {
        nk_sound_noise whole;
        nk_sound_noise split;
        float whole_samples[257];
        float split_samples[257];
        TEST_ASSERT_TRUE(nk_sound_noise_init(&whole, (nk_sound_noise_kind)kind, 123));
        TEST_ASSERT_TRUE(nk_sound_noise_init(&split, (nk_sound_noise_kind)kind, 123));
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&whole, whole_samples, 257));
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&split, split_samples, 64));
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&split, split_samples + 64, 193));
        TEST_ASSERT_EQUAL_FLOAT_ARRAY(whole_samples, split_samples, 257);
    }
}

// 開始値が0でも、一定の値に固まらないことを確認する。
static void test_zero_seed_still_produces_changing_noise(void) {
    for (int kind = NK_SOUND_NOISE_WHITE; kind <= NK_SOUND_NOISE_BROWN; ++kind) {
        nk_sound_noise noise;
        float samples[256];
        TEST_ASSERT_TRUE(nk_sound_noise_init(&noise, (nk_sound_noise_kind)kind, 0));
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&noise, samples, 256));
        float minimum = samples[0];
        float maximum = samples[0];
        for (size_t i = 1; i < 256; ++i) {
            minimum = samples[i] < minimum ? samples[i] : minimum;
            maximum = samples[i] > maximum ? samples[i] : maximum;
        }
        TEST_ASSERT_TRUE(minimum < maximum);
    }
}

typedef struct noise_stats {
    double sum;
    double energy;
    double difference;
    float previous;
    bool has_previous;
} noise_stats;

// 小さな出力領域を繰り返し使い、音の範囲・平均・変化量を集計する。
static noise_stats measure_noise(nk_sound_noise_kind kind) {
    nk_sound_noise noise;
    noise_stats stats = {0};
    float samples[256];
    TEST_ASSERT_TRUE(nk_sound_noise_init(&noise, kind, 42));

    for (int block = 0; block < 512; ++block) {
        TEST_ASSERT_TRUE(nk_sound_noise_fill(&noise, samples, 256));
        for (size_t i = 0; i < 256; ++i) {
            TEST_ASSERT_TRUE(isfinite(samples[i]));
            TEST_ASSERT_TRUE(samples[i] >= -1.0f && samples[i] <= 1.0f);
            double value = samples[i];
            stats.sum += value;
            stats.energy += value * value;
            if (stats.has_previous) {
                double delta = value - stats.previous;
                stats.difference += delta * delta;
            }
            stats.previous = samples[i];
            stats.has_previous = true;
        }
    }

    TEST_ASSERT_FLOAT_WITHIN(0.15f, 0.0f, (float)(stats.sum / 131072.0));
    TEST_ASSERT_TRUE(stats.energy / 131072.0 > 0.0025);
    TEST_ASSERT_TRUE(stats.energy / 131072.0 < 0.16);
    return stats;
}

// 音量の差を除いても、ピンク・ブラウンの順に変化が緩やかになる。
static void test_noise_colors_have_different_time_variation(void) {
    noise_stats white = measure_noise(NK_SOUND_NOISE_WHITE);
    noise_stats pink = measure_noise(NK_SOUND_NOISE_PINK);
    noise_stats brown = measure_noise(NK_SOUND_NOISE_BROWN);
    double white_change = white.difference / white.energy;
    double pink_change = pink.difference / pink.energy;
    double brown_change = brown.difference / brown.energy;

    TEST_ASSERT_TRUE(white_change > 1.5 && white_change < 2.5);
    TEST_ASSERT_TRUE(pink_change < white_change * 0.5);
    TEST_ASSERT_TRUE(brown_change < pink_change * 0.1);
}

// 再現性・分割生成・音声範囲と、ノイズごとの変化を確認する。
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_invalid_arguments_preserve_sequence);
    RUN_TEST(test_uninitialized_generator_is_rejected);
    RUN_TEST(test_same_seed_reproduces_samples);
    RUN_TEST(test_chunk_boundaries_do_not_reset_noise);
    RUN_TEST(test_zero_seed_still_produces_changing_noise);
    RUN_TEST(test_noise_colors_have_different_time_variation);
    return UNITY_END();
}
