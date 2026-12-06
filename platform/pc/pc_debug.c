#include "pc_debug.h"

#include "nk_app_state.h"
#include "nk_ui_store.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- PNG エンコーダ（無圧縮 DEFLATE）
 */

static void write_be32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)((v >> 24) & 0xFFU);
    dst[1] = (uint8_t)((v >> 16) & 0xFFU);
    dst[2] = (uint8_t)((v >> 8) & 0xFFU);
    dst[3] = (uint8_t)(v & 0xFFU);
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    uint32_t c = crc;
    for (size_t i = 0; i < len; i++) {
        c ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) {
            c = (c & 1U) ? ((c >> 1) ^ 0xEDB88320U) : (c >> 1);
        }
    }
    return c;
}

static bool write_png_chunk(FILE *fp, const char type[4], const uint8_t *data, size_t len) {
    uint8_t len_buf[4];
    write_be32(len_buf, (uint32_t)len);
    if (fwrite(len_buf, 1, 4, fp) != 4 || fwrite(type, 1, 4, fp) != 4) {
        return false;
    }
    if (len > 0 && fwrite(data, 1, len, fp) != len) {
        return false;
    }
    uint32_t crc = 0xFFFFFFFFU;
    crc = crc32_update(crc, (const uint8_t *)type, 4);
    if (len > 0) {
        crc = crc32_update(crc, data, len);
    }
    crc ^= 0xFFFFFFFFU;
    uint8_t crc_buf[4];
    write_be32(crc_buf, crc);
    return fwrite(crc_buf, 1, 4, fp) == 4;
}

bool nk_pc_write_png_xrgb8888(const char *path, const uint32_t *pixels, int width, int height) {
    if (path == NULL || pixels == NULL || width <= 0 || height <= 0) {
        return false;
    }

    size_t row_bytes = 1U + (size_t)width * 3U;
    size_t raw_size = row_bytes * (size_t)height;
    uint8_t *raw = (uint8_t *)malloc(raw_size);
    if (raw == NULL) {
        return false;
    }

    uint32_t adler_s1 = 1U;
    uint32_t adler_s2 = 0U;
    for (int y = 0; y < height; y++) {
        uint8_t *row = raw + (size_t)y * row_bytes;
        row[0] = 0U; /* PNG Filter Type 0 (None) */
        for (int x = 0; x < width; x++) {
            uint32_t px = pixels[(size_t)y * (size_t)width + (size_t)x];
            row[1U + (size_t)x * 3U + 0U] = (uint8_t)((px >> 16) & 0xFFU);
            row[1U + (size_t)x * 3U + 1U] = (uint8_t)((px >> 8) & 0xFFU);
            row[1U + (size_t)x * 3U + 2U] = (uint8_t)(px & 0xFFU);
        }
        for (size_t k = 0; k < row_bytes; k++) {
            adler_s1 = (adler_s1 + row[k]) % 65521U;
            adler_s2 = (adler_s2 + adler_s1) % 65521U;
        }
    }

    const size_t max_block = 65535U;
    size_t num_blocks = (raw_size + max_block - 1U) / max_block;
    if (num_blocks == 0) {
        num_blocks = 1;
    }
    size_t zlib_size = 2U + raw_size + num_blocks * 5U + 4U;
    uint8_t *zlib_buf = (uint8_t *)malloc(zlib_size);
    if (zlib_buf == NULL) {
        free(raw);
        return false;
    }

    size_t pos = 0;
    zlib_buf[pos++] = 0x78U;
    zlib_buf[pos++] = 0x01U;

    size_t remaining = raw_size;
    size_t offset = 0;
    while (remaining > 0) {
        size_t chunk = remaining > max_block ? max_block : remaining;
        remaining -= chunk;
        zlib_buf[pos++] = (remaining == 0) ? 0x01U : 0x00U;
        uint16_t len16 = (uint16_t)chunk;
        uint16_t nlen16 = (uint16_t)(~len16);
        zlib_buf[pos++] = (uint8_t)(len16 & 0xFFU);
        zlib_buf[pos++] = (uint8_t)((len16 >> 8) & 0xFFU);
        zlib_buf[pos++] = (uint8_t)(nlen16 & 0xFFU);
        zlib_buf[pos++] = (uint8_t)((nlen16 >> 8) & 0xFFU);
        memcpy(zlib_buf + pos, raw + offset, chunk);
        pos += chunk;
        offset += chunk;
    }
    free(raw);

    uint32_t adler = (adler_s2 << 16) | adler_s1;
    write_be32(zlib_buf + pos, adler);
    pos += 4U;

    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        free(zlib_buf);
        return false;
    }

    static const uint8_t k_sig[8] = {0x89U, 'P', 'N', 'G', 0x0DU, 0x0AU, 0x1AU, 0x0AU};
    uint8_t ihdr[13];
    write_be32(ihdr + 0, (uint32_t)width);
    write_be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8U;  /* bit depth */
    ihdr[9] = 2U;  /* color type: RGB */
    ihdr[10] = 0U; /* compression */
    ihdr[11] = 0U; /* filter */
    ihdr[12] = 0U; /* interlace */

    bool ok = (fwrite(k_sig, 1, 8, fp) == 8) && write_png_chunk(fp, "IHDR", ihdr, sizeof(ihdr)) &&
              write_png_chunk(fp, "IDAT", zlib_buf, pos) && write_png_chunk(fp, "IEND", NULL, 0);

    (void)fclose(fp);
    free(zlib_buf);
    return ok;
}

/* ---------------------------------------------------------------- CLI・ショートカット */

void nk_pc_debug_parse_args(int argc, char *argv[], nk_pc_debug_options *out_opts) {
    if (out_opts == NULL) {
        return;
    }
    out_opts->initial_state = NK_UX7_NONE;
    out_opts->fast_forward_min = 0;
    out_opts->capture_dir = NULL;
    out_opts->open_debug_screen = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--debug-state") == 0 && i + 1 < argc) {
            out_opts->initial_state = nk_ux7_state_from_code(argv[++i]);
        } else if (strcmp(argv[i], "--fast-forward") == 0 && i + 1 < argc) {
            out_opts->fast_forward_min = strtoll(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--capture-ux7") == 0 && i + 1 < argc) {
            out_opts->capture_dir = argv[++i];
        } else if (strcmp(argv[i], "--debug-ui") == 0) {
            out_opts->open_debug_screen = true;
        }
    }
}

static void step_debug_state(int delta) {
    int cur = (int)nk_app_state_get_debug_state();
    int next = (cur < 0) ? (delta > 0 ? 0 : (int)NK_UX7_COUNT - 1) : (cur + delta);
    if (next < 0) {
        next = (int)NK_UX7_COUNT - 1;
    } else if (next >= (int)NK_UX7_COUNT) {
        next = 0;
    }
    nk_ux7_state_id target = (nk_ux7_state_id)next;
    nk_app_state_set_debug_state(target);
    const nk_ux7_state_meta *meta = nk_ux7_state_info(target);
    if (meta != NULL) {
        SDL_Log("[Debug] UX-7 %02d/%02d: %s (%s)", next + 1, (int)NK_UX7_COUNT, meta->code,
                meta->jp_name);
        nk_ui_open(meta->default_screen);
    }
}

bool nk_pc_debug_handle_key(const SDL_KeyboardEvent *kev, const uint32_t *framebuffer, int width,
                            int height) {
    if (kev == NULL) {
        return false;
    }
    if (kev->key == SDLK_F12 || ((kev->mod & SDL_KMOD_CTRL) != 0 && kev->key == SDLK_D)) {
        if (nk_ui_current() == NK_UI_DEBUG) {
            nk_ui_open(NK_UI_HOME);
        } else {
            nk_ui_open(NK_UI_DEBUG);
        }
        return true;
    }
    if (kev->key == SDLK_LEFTBRACKET) {
        step_debug_state(-1);
        return true;
    }
    if (kev->key == SDLK_RIGHTBRACKET) {
        step_debug_state(1);
        return true;
    }
    if (kev->key == SDLK_F6) {
        nk_app_state_fast_forward_ms(15 * INT64_C(60000));
        SDL_Log("[Debug] 時刻を +15 分早送りしました");
        return true;
    }
    if (kev->key == SDLK_F7) {
        nk_app_state_fast_forward_ms(60 * INT64_C(60000));
        SDL_Log("[Debug] 時刻を +1 時間早送りしました");
        return true;
    }
    if (kev->key == SDLK_F8) {
        nk_app_state_reset_clock();
        SDL_Log("[Debug] 仮想時刻をリセットしました");
        return true;
    }
    if (kev->key == SDLK_F9 && framebuffer != NULL) {
        const nk_ux7_state_meta *meta = nk_ux7_state_info(nk_app_state_get_debug_state());
        char fname[128];
        if (meta != NULL) {
            (void)snprintf(fname, sizeof(fname), "ux7_%02d_%s.png", (int)meta->id + 1, meta->code);
        } else {
            (void)snprintf(fname, sizeof(fname), "ux7_screen.png");
        }
        if (nk_pc_write_png_xrgb8888(fname, framebuffer, width, height)) {
            SDL_Log("[Debug] スクリーンショットを保存しました: %s", fname);
        }
        return true;
    }
    return false;
}

int nk_pc_capture_all_ux7(const char *out_dir, lv_display_t *disp, const uint32_t *framebuffer,
                          int width, int height) {
    if (out_dir == NULL || out_dir[0] == '\0' || disp == NULL || framebuffer == NULL) {
        return 1;
    }
    (void)SDL_CreateDirectory(out_dir);

    int failed = 0;
    for (int i = 0; i < (int)NK_UX7_COUNT; i++) {
        const nk_ux7_state_meta *meta = nk_ux7_state_info((nk_ux7_state_id)i);
        if (meta == NULL) {
            continue;
        }
        nk_app_state_set_debug_state(meta->id);
        nk_ui_open(meta->default_screen);
        /* 結果の行や欠損区間が下に配置される状態は、主対象がはっきり映る位置へ調整 */
        if (meta->id == NK_UX7_CURTAIN_PENDING || meta->id == NK_UX7_CURTAIN_OK ||
            meta->id == NK_UX7_CURTAIN_FAILED || meta->id == NK_UX7_CURTAIN_UNCONFIRMED) {
            nk_ui_scroll_by(-130);
        } else if (meta->id == NK_UX7_PARTIAL_GAP) {
            nk_ui_scroll_by(-170);
        } else if (meta->id == NK_UX7_CURTAIN_AUTH) {
            nk_ui_scroll_by(-120);
        }
        lv_timer_handler();
        lv_refr_now(disp);

        char path[512];
        (void)snprintf(path, sizeof(path), "%s/%02d_%s.png", out_dir, i + 1, meta->code);
        if (!nk_pc_write_png_xrgb8888(path, framebuffer, width, height)) {
            SDL_Log("[Capture] 保存失敗: %s", path);
            failed++;
        } else {
            SDL_Log("[Capture] %02d/%02d %s -> %s", i + 1, (int)NK_UX7_COUNT, meta->code, path);
        }
    }

    nk_app_state_set_debug_state(NK_UX7_NONE);
    nk_ui_open(NK_UI_HOME);
    return failed == 0 ? 0 : 1;
}
