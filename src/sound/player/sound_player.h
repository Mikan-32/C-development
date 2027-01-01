#ifndef NK_SOUND_PLAYER_H
#define NK_SOUND_PLAYER_H

#include "sound_noise.h"

typedef struct nk_sound_player nk_sound_player;

// 再生状態のコピー。effective_gainは音量とフェードを合わせた現在の倍率。
typedef struct nk_sound_player_state {
    bool playing;
    bool fading;
    bool failed;
    bool file_source;
    float volume;
    float effective_gain;
    nk_sound_noise_kind kind;
    uint64_t generated_frames;
} nk_sound_player_state;

/*
 * 作成・操作・更新・破棄は同じSDLメインスレッドから呼ぶ。
 * 音声生成だけはSDLのコールバックで行い、LVGLには触れない。
 * 自動停止した後も、updateを定期的に呼んでデバイスを一時停止する。
 */

// 音声デバイスを作る。初期音量は0.35。失敗時はNULLとSDL_GetErrorで確認する。
nk_sound_player *nk_sound_player_create(void);

// ストリームと、この部品が取得したSDL音声機能の参照を解放する。NULLも可。
void nk_sound_player_destroy(nk_sound_player *player);

// ノイズを再生する。duration_msはフェード開始までの長さで、0なら時間制限なし。
bool nk_sound_player_play_noise(nk_sound_player *player, nk_sound_noise_kind kind, uint32_t seed,
                                uint64_t duration_ms);

// Oggを繰り返し再生する。duration_msの意味はノイズ再生と同じ。
bool nk_sound_player_play_ogg(nk_sound_player *player, const char *path, uint64_t duration_ms);

// 音量を0～1で設定する。不正な値では現在の音量を変更しない。
bool nk_sound_player_set_volume(nk_sound_player *player, float volume);

// フェードを待たず手動停止し、次回に古い音声データを持ち越さない。
bool nk_sound_player_stop(nk_sound_player *player);

// 状態を確認し、終了時はデバイスを一時停止する。再生失敗はstate.failedで返す。
bool nk_sound_player_update(nk_sound_player *player, nk_sound_player_state *out_state);

#endif
