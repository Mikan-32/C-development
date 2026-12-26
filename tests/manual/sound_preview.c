#include "sound_player.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <string.h>

// 指定したノイズを5秒鳴らし、10秒かけて小さくして終了する。
int main(int argc, char *argv[]) {
    const char *name = argc > 1 ? argv[1] : "white";
    nk_sound_noise_kind kind;
    if (strcmp(name, "white") == 0)
        kind = NK_SOUND_NOISE_WHITE;
    else if (strcmp(name, "pink") == 0)
        kind = NK_SOUND_NOISE_PINK;
    else if (strcmp(name, "brown") == 0)
        kind = NK_SOUND_NOISE_BROWN;
    else {
        fprintf(stderr, "Usage: nk_sound_preview [white|pink|brown]\n");
        return 2;
    }

    nk_sound_player *player = nk_sound_player_create();
    if (player == NULL) {
        fprintf(stderr, "Audio initialization failed: %s\n", SDL_GetError());
        return 1;
    }
    int result = 0;
    if (!nk_sound_player_play_noise(player, kind, 42, 5000)) {
        fprintf(stderr, "Playback failed: %s\n", SDL_GetError());
        result = 1;
    } else {
        printf("Playing %s for 5 seconds, then fading for 10 seconds.\n", name);
        nk_sound_player_state state;
        do {
            if (!nk_sound_player_update(player, &state) || state.failed) {
                fprintf(stderr, "Audio processing failed.\n");
                result = 1;
                break;
            }
            SDL_Delay(20);
        } while (state.playing);
    }
    nk_sound_player_destroy(player);
    return result;
}
