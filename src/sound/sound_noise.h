#ifndef NK_SOUND_NOISE_H
#define NK_SOUND_NOISE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NK_SOUND_SAMPLE_RATE 48000
#define NK_SOUND_PINK_ROWS   16

// ファイルを使わずに生成する、3種類のノイズ。
typedef enum nk_sound_noise_kind {
    NK_SOUND_NOISE_WHITE = 0,
    NK_SOUND_NOISE_PINK,
    NK_SOUND_NOISE_BROWN
} nk_sound_noise_kind;

// 生成の続きに必要な状態。初期化後の変更は以下の関数へ任せる。
// 同じオブジェクトへの操作は直列に呼ぶ。動的なメモリー確保は行わない。
typedef struct nk_sound_noise {
    nk_sound_noise_kind kind;
    uint32_t random_state;
    uint32_t pink_counter;
    float pink_rows[NK_SOUND_PINK_ROWS];
    float brown;
} nk_sound_noise;

// 種類と開始値を指定して初期化する。seedが0なら既定の開始値を使う。
// 不正な引数の場合はfalseを返し、出力先を変更しない。
bool nk_sound_noise_init(nk_sound_noise *noise, nk_sound_noise_kind kind, uint32_t seed);

// 48kHzで再生するモノラルのfloat音声を、-1～1の範囲で生成する。
// frames個の領域を呼び出し側が用意する。framesが0なら出力先はNULLでもよい。
// 連続再生では再初期化せず、同じnoiseを引き続き使う。
// 不正な引数ではfalseを返し、生成状態と出力を変更しない。
bool nk_sound_noise_fill(nk_sound_noise *noise, float *out_samples, size_t frames);

#endif
