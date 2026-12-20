#include "android_night_service.h"

#include "android_bridge.h"

#include <SDL3/SDL.h>
#include <stdatomic.h>

static SDL_InitState s_init;
static SDL_Mutex *s_lock;

// 計測と再生の利用状態は、ロックを取ってから変更する。
static bool s_measurement;
static unsigned int s_measurement_flags;
static bool s_playback;
static bool s_retry;
static uint64_t s_retry_at;

// JNI通知と計測スレッドからも使う値は、atomicで共有する。
static atomic_bool s_unavailable = true;
static atomic_bool s_stop_requested;
static atomic_bool s_audible;

// UIと保存スレッドからの変更を直列にする。
// JNI通知ではこのロックを取らない。
static bool lock_service(void) {
    if (SDL_ShouldInit(&s_init)) {
        s_lock = SDL_CreateMutex();
        SDL_SetInitialized(&s_init, s_lock != NULL);
    }

    if (s_lock == NULL)
        return false;

    SDL_LockMutex(s_lock);
    return true;
}

// 現在の利用者に合わせて、フラグと常駐通知をまとめて更新する。
static nk_result apply_current(void) {
    // OSに止められたサービスを、終了処理から勝手に再起動しない。
    if (atomic_load(&s_unavailable))
        return NK_OK;

    if (!s_measurement && !s_playback)
        return nk_android_bridge_night_stop_raw();

    unsigned int flags = s_measurement ? s_measurement_flags : 0U;

    if (s_playback)
        flags |= NK_ANDROID_NIGHT_PLAYBACK;

    const char *body = s_measurement
                           ? (s_playback ? "計測と入眠サウンドの再生中" : "計測を継続しています")
                           : "入眠サウンドを再生中";

    return nk_android_bridge_night_start_raw(flags, "ねむのき", body);
}

// 利用終了の更新に失敗した場合は、後から再試行できるようにする。
static nk_result release_current(void) {
    nk_result result = apply_current();
    s_retry = result != NK_OK;

    uint64_t now_ms = SDL_GetTicks();
    s_retry_at = now_ms > UINT64_MAX - 1000 ? UINT64_MAX : now_ms + 1000;

    return result;
}

// 明示的な開始操作だけがサービスを新しく開始できる。
static nk_result start_request(unsigned int flags, const char *title, const char *body) {
    bool was_unavailable = atomic_exchange(&s_unavailable, false);

    if (was_unavailable && !s_measurement && !s_playback)
        atomic_store(&s_stop_requested, false);

    nk_result result = nk_android_bridge_night_start_raw(flags, title, body);

    if (result != NK_OK && was_unavailable)
        atomic_store(&s_unavailable, true);

    return result;
}

// 計測側の利用を開始する。
// 再生側が使っていればPLAYBACKを残す。
nk_result nk_android_bridge_night_start(unsigned int flags, const char *title, const char *body) {
    const unsigned int allowed = NK_ANDROID_NIGHT_MIC | NK_ANDROID_NIGHT_PLAYBACK;

    if ((flags & ~allowed) != 0U || title == NULL || body == NULL)
        return NK_ERROR_ARGUMENT;

    if (!lock_service())
        return NK_ERROR_MEMORY;

    unsigned int merged = flags | (s_playback ? NK_ANDROID_NIGHT_PLAYBACK : 0U);

    nk_result result =
        start_request(merged, title, s_playback ? "計測と入眠サウンドの再生中" : body);

    if (result == NK_OK) {
        s_measurement = true;
        s_measurement_flags = flags;
        s_retry = false;
    }

    SDL_UnlockMutex(s_lock);
    return result;
}

// 保存完了後に計測側の利用を外す。
// 再生中ならサービス自体は残す。
nk_result nk_android_bridge_night_stop_now(void) {
    if (!lock_service())
        return NK_ERROR_MEMORY;

    s_measurement = false;
    s_measurement_flags = 0;

    nk_result result = release_current();

    SDL_UnlockMutex(s_lock);
    return result;
}

// 音を出す前に再生側の利用を開始する。
// 失敗した場合は利用中にしない。
nk_result nk_android_bridge_playback_start(void) {
    if (!lock_service())
        return NK_ERROR_MEMORY;

    nk_result result = NK_OK;

    if (s_playback)
        result = atomic_load(&s_unavailable) ? NK_ERROR_NOT_RUNNING : NK_OK;
    else if (s_measurement && atomic_load(&s_unavailable))
        result = NK_ERROR_NOT_RUNNING;
    else {
        unsigned int flags = (s_measurement ? s_measurement_flags : 0U) | NK_ANDROID_NIGHT_PLAYBACK;

        result =
            start_request(flags, "ねむのき",
                          s_measurement ? "計測と入眠サウンドの再生中" : "入眠サウンドを再生中");

        if (result == NK_OK) {
            s_playback = true;
            s_retry = false;
        }
    }

    SDL_UnlockMutex(s_lock);
    return result;
}

// 再生側の利用だけを外す。
// 計測中なら計測用のサービスを残す。
nk_result nk_android_bridge_playback_stop(void) {
    atomic_store(&s_audible, false);

    if (!lock_service())
        return NK_ERROR_MEMORY;

    nk_result result = NK_OK;

    if (s_playback) {
        s_playback = false;
        result = release_current();
    }

    SDL_UnlockMutex(s_lock);
    return result;
}

// 通知などからの停止要求を、SDLメインスレッドへ渡す。
void nk_android_bridge_request_playback_stop(void) {
    atomic_store(&s_stop_requested, true);
}

// 停止要求を一度だけ取り出す。
bool nk_android_bridge_take_playback_stop(void) {
    return atomic_exchange(&s_stop_requested, false);
}

// サービスが失われたら再起動せず、音声も終了させる。
void nk_android_bridge_night_observe(int state) {
    if (state == NK_ANDROID_NIGHT_STARTED)
        atomic_store(&s_unavailable, false);
    else if (state == NK_ANDROID_NIGHT_STOPPED || state == NK_ANDROID_NIGHT_FAILED) {
        atomic_store(&s_unavailable, true);
        atomic_store(&s_audible, false);
        nk_android_bridge_request_playback_stop();
    }
}

// 失敗した利用終了の更新だけを、1秒以上空けて再試行する。
nk_result nk_android_bridge_night_update(uint64_t now_ms) {
    if (!lock_service())
        return NK_ERROR_MEMORY;

    nk_result result = NK_OK;

    if (s_retry && now_ms >= s_retry_at && !atomic_load(&s_stop_requested)) {
        result = apply_current();
        s_retry = result != NK_OK;
        s_retry_at = now_ms > UINT64_MAX - 1000 ? UINT64_MAX : now_ms + 1000;
    }

    SDL_UnlockMutex(s_lock);
    return result;
}

// UIスレッドから、音量0とフェードを反映した出力状態を渡す。
void nk_android_bridge_set_sound_audible(bool audible) {
    atomic_store(&s_audible, audible && !atomic_load(&s_unavailable));
}

// 計測スレッドでは、LVGLやプレーヤーへ触れずに出力状態だけを読む。
bool nk_android_bridge_sound_audible(void) {
    return atomic_load(&s_audible);
}

#ifdef NK_ANDROID_NIGHT_SERVICE_TESTING

// テスト間で、利用状態と通知を初期値へ戻す。
void nk_android_night_service_reset_for_test(void) {
    if (!lock_service())
        return;

    s_measurement = false;
    s_measurement_flags = 0;
    s_playback = false;
    s_retry = false;
    s_retry_at = 0;

    atomic_store(&s_unavailable, true);
    atomic_store(&s_stop_requested, false);
    atomic_store(&s_audible, false);

    SDL_UnlockMutex(s_lock);
}

#endif
