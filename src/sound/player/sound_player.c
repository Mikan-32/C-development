#include "sound_player.h"

#include "sound_envelope.h"
#include "sound_ogg.h"

#include <SDL3/SDL.h>
#if defined(__ANDROID__)
#include <time.h>
#endif

// 再生状態のコピー。kindはノイズ再生時だけ有効。effective_gainは現在の出力倍率。
struct nk_sound_player {
    SDL_AudioStream *stream;
    nk_sound_noise noise;
    nk_sound_envelope envelope;
    nk_sound_ogg *ogg;
    int sample_rate;
    int channels;
    bool active;
    bool failed;
    bool file_source;
    bool device_running;
    float volume;
    uint64_t generated_frames;
};

// Androidではスリープを含む経過時間、それ以外ではSDLの経過時間を使う。
static bool read_now_ms(uint64_t *out_ms) {
#if defined(__ANDROID__)
    struct timespec now;
    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0 || now.tv_sec < 0 || now.tv_nsec < 0 ||
        now.tv_nsec >= 1000000000L || (uint64_t)now.tv_sec > (UINT64_MAX - 999) / 1000)
        return false;
    *out_ms = (uint64_t)now.tv_sec * UINT64_C(1000) + (uint64_t)now.tv_nsec / UINT64_C(1000000);
#else
    *out_ms = SDL_GetTicks();
#endif
    return true;
}

// コールバックの失敗を記録し、それ以上の音声生成を止める。
static void fail_playback(nk_sound_player *player) {
    player->active = false;
    player->failed = true;
}

// 必要なフレーム数だけ音声を用意する。呼び出し時にはストリームがロック済み。
static void SDLCALL provide_audio(void *userdata, SDL_AudioStream *stream, int additional_amount,
                                  int total_amount) {
    (void)total_amount;
    nk_sound_player *player = userdata;

    if (!player->active || additional_amount <= 0)
        return;

    uint64_t now_ms;
    if (!read_now_ms(&now_ms)) {
        fail_playback(player);
        return;
    }

    size_t frame_bytes = sizeof(float) * (size_t)player->channels;
    size_t remaining = ((size_t)additional_amount + frame_bytes - 1) / frame_bytes;
    size_t generated = 0;
    float samples[1024];

    while (remaining != 0 && player->active) {
        size_t count = remaining < 512 ? remaining : 512;

        bool filled = player->ogg != NULL ? nk_sound_ogg_read_loop(player->ogg, samples, count)
                                          : nk_sound_noise_fill(&player->noise, samples, count);

        if (!filled) {
            fail_playback(player);
            return;
        }

        size_t ready = 0;

        for (; ready < count; ++ready) {
            uint64_t offset_ms =
                ((uint64_t)generated + ready) * 1000 / (uint64_t)player->sample_rate;

            nk_sound_envelope_value value;

            if (now_ms > UINT64_MAX - offset_ms ||
                !nk_sound_envelope_read(&player->envelope, now_ms + offset_ms, &value)) {
                fail_playback(player);
                break;
            }

            if (value.finished) {
                player->active = false;
                break;
            }

            for (int channel = 0; channel < player->channels; ++channel)
                samples[ready * (size_t)player->channels + (size_t)channel] *= value.gain;
        }

        if (ready != 0 && !SDL_PutAudioStreamData(stream, samples, (int)(ready * frame_bytes))) {
            fail_playback(player);
            return;
        }

        player->generated_frames += ready;
        generated += ready;
        remaining -= ready;

        if (!player->active && !SDL_FlushAudioStream(stream))
            fail_playback(player);
    }
}

// SDLの音声機能を取得し、停止状態のストリームを作る。
nk_sound_player *nk_sound_player_create(void) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        return NULL;
    nk_sound_player *player = SDL_calloc(1, sizeof(*player));
    if (player == NULL) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        SDL_SetError("Cannot allocate sound player");
        return NULL;
    }

    SDL_AudioSpec spec = {.format = SDL_AUDIO_F32, .channels = 1, .freq = NK_SOUND_SAMPLE_RATE};
    player->stream =
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, provide_audio, player);
    player->volume = 0.35f;
    player->sample_rate = NK_SOUND_SAMPLE_RATE;
    player->channels = 1;
    if (player->stream == NULL || !SDL_SetAudioStreamGain(player->stream, player->volume)) {
        nk_sound_player_destroy(player);
        return NULL;
    }
    return player;
}

// デバイスと音源を解放する。未作成を表すNULLの場合は何もしない。
void nk_sound_player_destroy(nk_sound_player *player) {
    if (player == NULL)
        return;

    if (player->stream != NULL)
        SDL_DestroyAudioStream(player->stream);

    nk_sound_ogg_close(player->ogg);
    SDL_free(player);
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

// 新しいOggの所有権を受け取り、失敗時も必ず解放する。
// 古い状態は、切り替えが成功するまで保持する。
static bool start_playback(nk_sound_player *player, const nk_sound_noise *noise, nk_sound_ogg *ogg,
                           uint64_t duration_ms) {
    uint64_t now_ms;
    nk_sound_envelope envelope;

    if (!read_now_ms(&now_ms) || !nk_sound_envelope_init(&envelope, now_ms, duration_ms)) {
        nk_sound_ogg_close(ogg);
        return SDL_SetError("Invalid sound timer");
    }

    nk_sound_ogg_format format = ogg != NULL ? nk_sound_ogg_get_format(ogg)
                                             : (nk_sound_ogg_format){NK_SOUND_SAMPLE_RATE, 1, 0};

    SDL_AudioSpec spec = {
        .format = SDL_AUDIO_F32, .channels = format.channels, .freq = format.sample_rate};

    bool was_running = player->device_running;

    if (!SDL_PauseAudioStreamDevice(player->stream)) {
        nk_sound_ogg_close(ogg);
        return false;
    }

    player->device_running = false;

    if (!SDL_LockAudioStream(player->stream)) {
        nk_sound_ogg_close(ogg);

        if (was_running)
            player->device_running = SDL_ResumeAudioStreamDevice(player->stream);

        return false;
    }

    if (!SDL_ClearAudioStream(player->stream) ||
        !SDL_SetAudioStreamFormat(player->stream, &spec, NULL)) {
        (void)SDL_UnlockAudioStream(player->stream);
        nk_sound_ogg_close(ogg);

        if (was_running)
            player->device_running = SDL_ResumeAudioStreamDevice(player->stream);

        return false;
    }

    nk_sound_ogg *old_ogg = player->ogg;
    player->ogg = ogg;

    if (noise != NULL)
        player->noise = *noise;

    player->sample_rate = format.sample_rate;
    player->channels = format.channels;
    player->envelope = envelope;
    player->active = true;
    player->failed = false;
    player->generated_frames = 0;

    (void)SDL_UnlockAudioStream(player->stream);
    nk_sound_ogg_close(old_ogg);

    player->device_running = SDL_ResumeAudioStreamDevice(player->stream);

    if (!player->device_running && SDL_LockAudioStream(player->stream)) {
        fail_playback(player);
        (void)SDL_UnlockAudioStream(player->stream);
    }

    return player->device_running;
}

// ノイズの種類を検証し、共通の再生切り替え処理へ渡す。
bool nk_sound_player_play_noise(nk_sound_player *player, nk_sound_noise_kind kind, uint32_t seed,
                                uint64_t duration_ms) {
    if (player == NULL)
        return SDL_SetError("Sound player is NULL");

    nk_sound_noise noise;

    if (!nk_sound_noise_init(&noise, kind, seed))
        return SDL_SetError("Invalid noise source");

    return start_playback(player, &noise, NULL, duration_ms);
}

// Oggを開けた場合だけ再生を切り替える。ファイルの保持と解放は共通処理へ任せる。
bool nk_sound_player_play_ogg(nk_sound_player *player, const char *path, uint64_t duration_ms) {
    if (player == NULL)
        return SDL_SetError("Sound player is NULL");

    nk_sound_ogg *ogg = nk_sound_ogg_open(path);

    if (ogg == NULL)
        return false;

    return start_playback(player, NULL, ogg, duration_ms);
}

// Oggを繰り返し再生する。duration_msの意味はノイズ再生と同じ。
bool nk_sound_player_play_ogg(nk_sound_player *player, const char *path, uint64_t duration_ms);

// フェードとは別に、SDLのストリーム音量を設定する。
bool nk_sound_player_set_volume(nk_sound_player *player, float volume) {
    if (player == NULL || !(volume >= 0.0f && volume <= 1.0f))
        return SDL_SetError("Sound volume must be between 0 and 1");
    if (!SDL_LockAudioStream(player->stream))
        return false;

    bool result = SDL_SetAudioStreamGain(player->stream, volume);
    if (result)
        player->volume = volume;
    (void)SDL_UnlockAudioStream(player->stream);
    return result;
}

// 生成と保留中のデータを止め、ロックを外してからデバイスを止める。
bool nk_sound_player_stop(nk_sound_player *player) {
    if (player == NULL)
        return SDL_SetError("Sound player is NULL");
    if (!SDL_LockAudioStream(player->stream))
        return false;

    player->active = false;
    bool cleared = SDL_ClearAudioStream(player->stream);
    player->failed = !cleared;
    (void)SDL_UnlockAudioStream(player->stream);
    bool paused = !player->device_running || SDL_PauseAudioStreamDevice(player->stream);
    if (paused)
        player->device_running = false;
    return cleared && paused;
}

// 期限を確認し、終了や失敗の場合はデバイスを一時停止して状態を返す。
bool nk_sound_player_update(nk_sound_player *player, nk_sound_player_state *out_state) {
    if (player == NULL || out_state == NULL)
        return SDL_SetError("Sound player or state is NULL");
    if (!SDL_LockAudioStream(player->stream))
        return false;

    nk_sound_envelope_value value = {0};
    if (player->active) {
        uint64_t now_ms;
        if (!read_now_ms(&now_ms) || !nk_sound_envelope_read(&player->envelope, now_ms, &value))
            fail_playback(player);
        else if (value.finished)
            player->active = false;
    }
    nk_sound_player_state state = {.playing = player->active,
                                   .fading = player->active && value.fading,
                                   .failed = player->failed,
                                   .file_source = player->ogg != NULL,
                                   .volume = player->volume,
                                   .effective_gain =
                                       player->active ? player->volume * value.gain : 0.0f,
                                   .kind = player->noise.kind,
                                   .generated_frames = player->generated_frames};
    (void)SDL_UnlockAudioStream(player->stream);

    if (!state.playing && player->device_running) {
        if (SDL_PauseAudioStreamDevice(player->stream))
            player->device_running = false;
        else if (SDL_LockAudioStream(player->stream)) {
            player->failed = true;
            state.failed = true;
            (void)SDL_UnlockAudioStream(player->stream);
        }
    }
    *out_state = state;
    return true;
}
