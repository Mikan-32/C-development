#ifndef NK_SOUND_OGG_H
#define NK_SOUND_OGG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct nk_sound_ogg nk_sound_ogg;

// ステレオでは、同じ時刻の左右のサンプルを合わせて1フレームと数える。
typedef struct nk_sound_ogg_format {
    int sample_rate;
    int channels;
    uint32_t frames;
} nk_sound_ogg_format;

// 同梱用の30～60秒のOggを開く。モノラル・ステレオに対応し、失敗時はNULL。
nk_sound_ogg *nk_sound_ogg_open(const char *path);

// デコーダーと圧縮データを解放する。読み出しと同時に呼ばない。NULLも可。
void nk_sound_ogg_close(nk_sound_ogg *ogg);

// 読み出しに必要な形式を返す。NULLなら各項目が0の形式を返す。
nk_sound_ogg_format nk_sound_ogg_get_format(const nk_sound_ogg *ogg);

// frames×channels個のfloatへ読み出す。終端では先頭へ戻り、要求分を連続して埋める。
bool nk_sound_ogg_read_loop(nk_sound_ogg *ogg, float *samples, size_t frames);

#endif
