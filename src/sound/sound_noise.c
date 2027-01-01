#include "sound_noise.h"

// 呼び出し元が指定したノイズの種類を確認する。
static bool valid_kind(nk_sound_noise_kind kind) {
    return kind == NK_SOUND_NOISE_WHITE || kind == NK_SOUND_NOISE_PINK ||
           kind == NK_SOUND_NOISE_BROWN;
}

// ビット演算で次の値を作り、-1以上1未満の値へ変換する。
static float white_sample(nk_sound_noise *noise) {
    uint32_t value = noise->random_state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    noise->random_state = value;
    return (float)(value >> 8) / 8388608.0f - 1.0f;
}

// 変化の速さが異なる16段の値と、新しい白色雑音を重ねる。
static float pink_sample(nk_sound_noise *noise) {
    uint32_t counter = ++noise->pink_counter;
    unsigned int row = 0;
    while (row < NK_SOUND_PINK_ROWS && (counter & 1U) == 0U) {
        counter >>= 1;
        ++row;
    }
    if (row < NK_SOUND_PINK_ROWS)
        noise->pink_rows[row] = white_sample(noise);

    float sum = white_sample(noise);
    for (unsigned int i = 0; i < NK_SOUND_PINK_ROWS; ++i)
        sum += noise->pink_rows[i];
    return sum / (float)(NK_SOUND_PINK_ROWS + 1);
}

// 前の値を多く残して変化を緩やかにし、音量を補正する。
static float brown_sample(nk_sound_noise *noise) {
    noise->brown = 0.9995f * noise->brown + 0.0005f * white_sample(noise);
    return noise->brown * 16.0f;
}

// 音声の有効範囲を超えた部分を、-1～1へ収める。
static float limit_sample(float value) {
    if (value < -1.0f)
        return -1.0f;
    if (value > 1.0f)
        return 1.0f;
    return value;
}

// 種類を検証してから、新しい生成状態をまとめて設定する。
bool nk_sound_noise_init(nk_sound_noise *noise, nk_sound_noise_kind kind, uint32_t seed) {
    if (noise == NULL || !valid_kind(kind))
        return false;

    nk_sound_noise initialized = {.kind = kind,
                                  .random_state = seed == 0 ? UINT32_C(0x6D2B79F5) : seed};

    if (kind == NK_SOUND_NOISE_PINK)
        for (unsigned int i = 0; i < NK_SOUND_PINK_ROWS; ++i)
            initialized.pink_rows[i] = white_sample(&initialized);

    *noise = initialized;
    return true;
}

// 前回の状態を引き継いで、指定された個数の音声データを埋める。
bool nk_sound_noise_fill(nk_sound_noise *noise, float *out_samples, size_t frames) {
    if (noise == NULL || noise->random_state == 0 || !valid_kind(noise->kind) ||
        (frames != 0 && out_samples == NULL))
        return false;

    for (size_t i = 0; i < frames; ++i) {
        float sample;
        if (noise->kind == NK_SOUND_NOISE_WHITE)
            sample = white_sample(noise) * 0.25f;
        else if (noise->kind == NK_SOUND_NOISE_PINK)
            sample = pink_sample(noise);
        else
            sample = brown_sample(noise);
        out_samples[i] = limit_sample(sample);
    }
    return true;
}
