#include "sound_envelope.h"

#include <stddef.h>

// 有限タイマーの加算が桁あふれしないことを確認し、終了時刻を作る。
bool nk_sound_envelope_init(nk_sound_envelope *envelope, uint64_t now_ms, uint64_t duration_ms) {
    if (envelope == NULL)
        return false;
    if (duration_ms != 0 && (duration_ms > UINT64_MAX - NK_SOUND_FADE_MS ||
                             now_ms > UINT64_MAX - duration_ms - NK_SOUND_FADE_MS))
        return false;

    nk_sound_envelope value = {
        .initialized = true, .limited = duration_ms != 0, .started_ms = now_ms};
    if (value.limited) {
        value.fade_at_ms = now_ms + duration_ms;
        value.stop_at_ms = value.fade_at_ms + NK_SOUND_FADE_MS;
    }
    *envelope = value;
    return true;
}

// フェード開始までは1、10秒かけて0、停止後は終了済みとして返す。
bool nk_sound_envelope_read(const nk_sound_envelope *envelope, uint64_t now_ms,
                            nk_sound_envelope_value *out_value) {
    if (envelope == NULL || out_value == NULL || !envelope->initialized ||
        now_ms < envelope->started_ms)
        return false;

    nk_sound_envelope_value value = {.gain = 1.0f};
    if (envelope->limited && now_ms >= envelope->stop_at_ms) {
        value.gain = 0.0f;
        value.finished = true;
    } else if (envelope->limited && now_ms >= envelope->fade_at_ms) {
        value.gain = (float)(envelope->stop_at_ms - now_ms) / (float)NK_SOUND_FADE_MS;
        value.fading = true;
    }
    *out_value = value;
    return true;
}
