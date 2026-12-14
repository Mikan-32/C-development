/*
 * PC 版のデバッグ設定・時刻早送り・UX-7 全 24 状態スクリーンショット出力（ADR-0011 段 4）
 */
#ifndef NK_PC_DEBUG_H
#define NK_PC_DEBUG_H

#include "lvgl.h"
#include "nk_ux7.h"

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct nk_pc_debug_options {
    nk_ux7_state_id initial_state; /* --debug-state <ST-...>（未指定は NK_UX7_NONE） */
    int64_t fast_forward_min;      /* --fast-forward <分> */
    const char *capture_dir;       /* --capture-ux7 <出力フォルダ> */
    bool open_debug_screen;        /* --debug-ui */
} nk_pc_debug_options;

/* コマンドライン引数を解釈する */
void nk_pc_debug_parse_args(int argc, char *argv[], nk_pc_debug_options *out_opts);

/* PC 版のデバッグ用ショートカット（F12: デバッグ画面、[ / ]: 24状態切替、F6/F7/F8: 時刻早送り） */
bool nk_pc_debug_handle_key(const SDL_KeyboardEvent *kev, const uint32_t *framebuffer, int width,
                            int height);

/* XRGB8888 / ARGB8888 フレームバッファを標準 PNG ファイルへ保存する */
bool nk_pc_write_png_xrgb8888(const char *path, const uint32_t *pixels, int width, int height);

/* UX-7 の全 24 状態を順番に描画し、out_dir へ 01_ST-...png 〜 24_ST-...png を出力する */
int nk_pc_capture_all_ux7(const char *out_dir, lv_display_t *disp, const uint32_t *framebuffer,
                          int width, int height);

#endif /* NK_PC_DEBUG_H */
