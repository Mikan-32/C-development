#pragma once

#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>

// TTFフォントを読み込んでLVGLのデフォルトテーマに適用する（SDL_LoadFile経由でAndroid
// assetsにも対応）
bool nk_ui_font_init(lv_display_t *disp, const char *ttf_path, int32_t font_size);

// 呼び出し側が保持するTTFメモリを借用してLVGLのデフォルトテーマに適用する
bool nk_ui_font_init_memory(lv_display_t *disp, const void *ttf_data, size_t ttf_size,
                            int32_t font_size);

// 確保したフォントとメモリを解放する
void nk_ui_font_deinit(void);
