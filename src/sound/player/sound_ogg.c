#include "sound_ogg.h"

#include <SDL3/SDL.h>
#include <limits.h>

// 実装本体はCMakeで別にコンパイルするため、ここでは宣言だけを読む。
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"

struct nk_sound_ogg {
    unsigned char *data;
    stb_vorbis *decoder;
    nk_sound_ogg_format format;
    uint32_t position;
};

// 圧縮データを参照するデコーダーを先に閉じ、その後でデータを解放する。
void nk_sound_ogg_close(nk_sound_ogg *ogg) {
    if (ogg == NULL)
        return;

    if (ogg->decoder != NULL)
        stb_vorbis_close(ogg->decoder);

    SDL_free(ogg->data);
    SDL_free(ogg);
}

// SDL経由で同梱ファイルを読み、形式・長さを検証してから使用可能にする。
nk_sound_ogg *nk_sound_ogg_open(const char *path) {
    if (path == NULL || path[0] == '\0') {
        SDL_SetError("Ogg path is empty");
        return NULL;
    }

    nk_sound_ogg *ogg = SDL_calloc(1, sizeof(*ogg));
    if (ogg == NULL) {
        SDL_SetError("Cannot allocate Ogg reader");
        return NULL;
    }

    size_t size = 0;
    ogg->data = SDL_LoadFile(path, &size);

    if (ogg->data == NULL)
        goto failed;

    if (size == 0 || size > 8U * 1024U * 1024U || size > INT_MAX) {
        SDL_SetError("Ogg file must be between 1 byte and 8 MiB");
        goto failed;
    }

    int error = 0;
    ogg->decoder = stb_vorbis_open_memory(ogg->data, (int)size, &error, NULL);

    if (ogg->decoder == NULL) {
        SDL_SetError("Cannot decode Ogg: %d", error);
        goto failed;
    }

    stb_vorbis_info info = stb_vorbis_get_info(ogg->decoder);
    uint32_t frames = stb_vorbis_stream_length_in_samples(ogg->decoder);

    if (stb_vorbis_get_error(ogg->decoder) != VORBIS__no_error ||
        (info.channels != 1 && info.channels != 2) || info.sample_rate < 8000 ||
        info.sample_rate > 192000 || (uint64_t)frames < (uint64_t)info.sample_rate * 30 ||
        (uint64_t)frames > (uint64_t)info.sample_rate * 60) {
        SDL_SetError("Ogg must be mono or stereo and between 30 and 60 seconds");
        goto failed;
    }

    ogg->format = (nk_sound_ogg_format){(int)info.sample_rate, info.channels, frames};
    return ogg;

failed:
    nk_sound_ogg_close(ogg);
    return NULL;
}

// デコーダーの内部構造を公開せず、再生に必要な値だけをコピーして返す。
nk_sound_ogg_format nk_sound_ogg_get_format(const nk_sound_ogg *ogg) {
    return ogg != NULL ? ogg->format : (nk_sound_ogg_format){0};
}

// 末尾を越える読み出しを分割し、次の部分を先頭から続けて読み出す。
bool nk_sound_ogg_read_loop(nk_sound_ogg *ogg, float *samples, size_t frames) {
    if (ogg == NULL || samples == NULL || frames > (size_t)INT_MAX / (size_t)ogg->format.channels)
        return SDL_SetError("Invalid Ogg output buffer or frame count");

    size_t done = 0;

    while (done < frames) {
        if (ogg->position == ogg->format.frames) {
            if (!stb_vorbis_seek_start(ogg->decoder))
                return SDL_SetError("Cannot rewind Ogg");

            ogg->position = 0;
        }

        size_t available = ogg->format.frames - ogg->position;
        size_t count = frames - done < available ? frames - done : available;

        int read = stb_vorbis_get_samples_float_interleaved(
            ogg->decoder, ogg->format.channels, samples + done * (size_t)ogg->format.channels,
            (int)(count * (size_t)ogg->format.channels));

        if (read != (int)count || stb_vorbis_get_error(ogg->decoder) != VORBIS__no_error)
            return SDL_SetError("Ogg ended early or could not be decoded");

        ogg->position += (uint32_t)read;
        done += (size_t)read;
    }

    return true;
}
