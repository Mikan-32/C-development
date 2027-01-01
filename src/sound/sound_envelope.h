#ifndef NK_SOUND_ENVELOPE_H
#define NK_SOUND_ENVELOPE_H

#include <stdbool.h>
#include <stdint.h>

#define NK_SOUND_FADE_MS UINT64_C(10000)

// 再生開始と、フェード開始・停止の時刻。変更は初期化関数へ任せる。
typedef struct nk_sound_envelope {
    bool initialized;
    bool limited;
    uint64_t started_ms;
    uint64_t fade_at_ms;
    uint64_t stop_at_ms;
} nk_sound_envelope;

// 現在の音量倍率と、フェード中・終了済みかを返す。
typedef struct nk_sound_envelope_value {
    float gain;
    bool fading;
    bool finished;
} nk_sound_envelope_value;

// duration_ms後から10秒フェードする。0なら手動停止まで再生する。
// 時刻には同じ基準の経過ミリ秒を使う。不正な引数では出力を変更しない。
bool nk_sound_envelope_init(nk_sound_envelope *envelope, uint64_t now_ms, uint64_t duration_ms);

// 指定時刻の倍率を計算する。時計の逆行や未初期化では出力を変更しない。
bool nk_sound_envelope_read(const nk_sound_envelope *envelope, uint64_t now_ms,
                            nk_sound_envelope_value *out_value);

#endif
