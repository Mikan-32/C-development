#include "ui_font.h"

#include "nk_theme.h"

#include <SDL3/SDL.h>
#include <stdio.h>

static lv_font_t *s_jp_font = NULL;
static void *s_font_buf = NULL;
static bool s_owns_buf = false;

bool nk_ui_font_init_memory(lv_display_t *disp, const void *ttf_data, size_t ttf_size,
                            int32_t font_size) {
    if (disp == NULL || ttf_data == NULL || ttf_size == 0) {
        return false;
    }

    nk_ui_font_deinit();

    int32_t scaled_size = nk_px(font_size);
    if (scaled_size <= 0) {
        scaled_size = nk_px(16);
    }

    s_jp_font = lv_tiny_ttf_create_data(ttf_data, ttf_size, scaled_size);
    if (s_jp_font == NULL) {
        SDL_Log("[Font Error] lv_tiny_ttf_create_data failed (size=%d)", (int)scaled_size);
        return false;
    }

    lv_theme_t *th = lv_theme_default_init(disp, NK_BRAND, NK_SERIES, true, s_jp_font);
    lv_display_set_theme(disp, th);
    return true;
}

bool nk_ui_font_init(lv_display_t *disp, const char *ttf_path, int32_t font_size) {
    if (disp == NULL || ttf_path == NULL) {
        return false;
    }

    size_t size = 0;
    void *data = SDL_LoadFile(ttf_path, &size);
    if (data == NULL || size == 0) {
        SDL_Log("[Font Error] Failed to load %s: %s", ttf_path, SDL_GetError());
        if (data != NULL) {
            SDL_free(data);
        }
        return false;
    }

    if (!nk_ui_font_init_memory(disp, data, size, font_size)) {
        SDL_free(data);
        return false;
    }

    s_font_buf = data;
    s_owns_buf = true;
    SDL_Log("[Font OK] Loaded %s (%zu bytes)", ttf_path, size);
    return true;
}

void nk_ui_font_deinit(void) {
    if (s_jp_font != NULL) {
        lv_tiny_ttf_destroy(s_jp_font);
        s_jp_font = NULL;
    }
    if (s_owns_buf && s_font_buf != NULL) {
        SDL_free(s_font_buf);
    }
    s_font_buf = NULL;
    s_owns_buf = false;
}
