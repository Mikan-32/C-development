#define _POSIX_C_SOURCE 200809L

#include "android_accel.h"
#include "android_bridge.h"
#include "android_night.h"
#include "android_saved_report.h"
#include "automode.h"
#include "curtain.h"
#include "data.h"
#include "data_consent.h"
#include "data_recovery.h"
#include "lvgl.h"
#include "nk_app_state.h"
#include "nk_db.h"
#include "nk_events.h"
#include "nk_theme.h"
#include "ui.h"
#include "ui_agreement.h"
#include "ui_font.h"
#include "ui_permissions.h"
#include "ui_privacy_settings.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <jni.h>
#include <sqlcipher/sqlite3.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NK_LOG_TAG           "NkAndroid"
#define NK_LOGICAL_BASE_W    390.0f
#define NK_DEFAULT_FB_W      1080
#define NK_DEFAULT_FB_H      2400
#define NK_PARTIAL_BUF_LINES 120
#define NK_PTR_QUEUE_SIZE    64
#define NK_KBD_QUEUE_SIZE    256

typedef struct {
    int32_t x;
    int32_t y;
    bool pressed;
    bool is_motion;
} nk_ptr_event;

static nk_data_recovery_report s_startup_recovery;

static SDL_Window *s_window = NULL;
static SDL_Renderer *s_renderer = NULL;
static SDL_Texture *s_texture = NULL;
static lv_display_t *s_disp = NULL;
static lv_indev_t *s_pointer_indev = NULL;
static lv_indev_t *s_kbd_indev = NULL;
static lv_group_t *s_default_group = NULL;
static uint32_t *s_draw_buf = NULL;
static int s_fb_w = 0;
static int s_fb_h = 0;
static void *s_font_data = NULL;
static size_t s_font_size = 0;
static nk_data *s_database = NULL;

static bool s_dirty = true;
static bool s_main_ui_ready = false;
static bool s_in_permissions = false;
static bool s_text_input_active = false;

static nk_ptr_event s_ptr_queue[NK_PTR_QUEUE_SIZE];
static size_t s_ptr_head = 0;
static size_t s_ptr_tail = 0;
static int32_t s_ptr_x = 0;
static int32_t s_ptr_y = 0;
static bool s_ptr_pressed = false;
static bool s_touch_active = false;
static SDL_FingerID s_active_finger = 0;

static uint32_t s_kbd_queue[NK_KBD_QUEUE_SIZE];
static size_t s_kbd_head = 0;
static size_t s_kbd_tail = 0;
static uint32_t s_kbd_last_key = 0;
static bool s_kbd_pressed = false;

/* パーミッション結果はコールバック（別スレッド可）から atomic 経由で UI スレッドへ渡す */
static atomic_int s_mic_perm_state = -1;   /* -1: 未確認, 0: 拒否, 1: 許可 */
static atomic_int s_notif_perm_state = -1; /* -1: 未確認, 0: 拒否, 1: 許可 */
static atomic_bool s_perm_update_pending = false;

static nk_app_job_state s_last_synced_job_state = NK_APP_JOB_IDLE;

static void goto_permissions(void);
static void goto_main_ui(void);

/* ---------------------------------------------------------------- 診断起動（TM-02） */

/* Diagnostic launch bypasses schema creation, recovery, consent writes, and measurement. */
static int show_saved_report(void) {
    unsigned char key[NK_ANDROID_DB_KEY_SIZE] = {0};
    char *directory = SDL_GetPrefPath("Mikan-32", "Nemunoki");
    char *path = NULL;
    nk_android_saved_report report = {0};
    char text[1024];
    nk_result result = NK_ERROR_IO;
    if (directory != NULL && SDL_asprintf(&path, "%snemunoki.db", directory) >= 0) {
        result = nk_android_bridge_db_key(key, sizeof(key));
        if (result == NK_OK) {
            result = nk_android_saved_report_read(path, key, sizeof(key), &report);
        }
    }
    nk_android_bridge_clear_key(key, sizeof(key));
    SDL_free(path);
    SDL_free(directory);
    if (result == NK_OK) {
        result = nk_android_saved_report_format(&report, text, sizeof(text));
    }
    if (result != NK_OK) {
        (void)snprintf(text, sizeof(text), "TM02 stored report failed: result=%d", (int)result);
    }
    (void)__android_log_print(result == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, NK_LOG_TAG,
                              "%s", text);
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "TM-02 saved measurement", text,
                                  NULL)) {
        SDL_Log("Saved report dialog failed: %s", SDL_GetError());
    }
    return result == NK_OK ? 0 : 1;
}

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnLaunch(
    JNIEnv *env, jclass bridge_class, jint reason, jint id);

static bool read_cipher_version(char *buffer, size_t buffer_size) {
    sqlite3 *database = NULL;
    sqlite3_stmt *statement = NULL;
    bool success = false;

    if (sqlite3_open(":memory:", &database) == SQLITE_OK &&
        sqlite3_prepare_v2(database, "PRAGMA cipher_version;", -1, &statement, NULL) == SQLITE_OK &&
        sqlite3_step(statement) == SQLITE_ROW) {
        const unsigned char *version = sqlite3_column_text(statement, 0);
        if (version != NULL && version[0] != '\0') {
            int length = snprintf(buffer, buffer_size, "SQLCipher: %s", (const char *)version);
            success = length >= 0 && (size_t)length < buffer_size;
        }
    }
    if (sqlite3_finalize(statement) != SQLITE_OK) {
        success = false;
    }
    if (database != NULL && sqlite3_close(database) != SQLITE_OK) {
        success = false;
    }
    return success;
}

/* The caller owns any returned database, including on schema/read failure. */
static nk_result open_application_database(nk_data **out_data, int *out_has_consent) {
    unsigned char key[NK_ANDROID_DB_KEY_SIZE] = {0};
    char *directory = NULL;
    char *path = NULL;
    nk_result result;

    if (out_data == NULL || out_has_consent == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    *out_data = NULL;
    *out_has_consent = 0;
    s_startup_recovery = (nk_data_recovery_report){0};

    directory = SDL_GetPrefPath("Mikan-32", "Nemunoki");
    if (directory == NULL) {
        result = NK_ERROR_IO;
        goto cleanup;
    }
    if (SDL_asprintf(&path, "%snemunoki.db", directory) < 0) {
        result = NK_ERROR_MEMORY;
        goto cleanup;
    }

    result = nk_android_bridge_db_key(key, sizeof(key));
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_data_open(out_data, path, key, sizeof(key));
    nk_android_bridge_clear_key(key, sizeof(key));
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_data_create_schema(*out_data);
    if (result != NK_OK) {
        goto cleanup;
    }
    /* A live worker must never be mistaken for a process that died. */
    if (!nk_android_accel_is_active()) {
        SDL_Time now;
        if (!SDL_GetCurrentTime(&now) || now < 0) {
            result = NK_ERROR_IO;
            goto cleanup;
        }
        result =
            nk_data_recover_unfinished(*out_data, (int64_t)(now / 1000000), &s_startup_recovery);
        if (result != NK_OK) {
            goto cleanup;
        }
        (void)__android_log_print(
            ANDROID_LOG_INFO, NK_LOG_TAG,
            "Recovery check: recovered=%d interrupted=%d user_stops=%d epochs_added=%d q04=%d",
            s_startup_recovery.recovered_sessions, s_startup_recovery.interrupted_sessions,
            s_startup_recovery.completed_user_stops, s_startup_recovery.added_epochs,
            s_startup_recovery.q04_sessions);
    }
    result = nk_db_bind(*out_data);
    if (result == NK_OK) {
        nk_data_consent_init();
        result = nk_data_has_versioned_consent(*out_data, NK_DATA_CONSENT_CURRENT_VERSION_TEXT,
                                               out_has_consent);
    }

cleanup:
    nk_android_bridge_clear_key(key, sizeof(key));
    SDL_free(path);
    SDL_free(directory);
    if (result != NK_OK) {
        *out_has_consent = 0;
    }
    return result;
}

/* ---------------------------------------------------------------- 入力・IME 制御 */

static void kbd_push(uint32_t key) {
    size_t next = (s_kbd_head + 1) % NK_KBD_QUEUE_SIZE;
    if (next == s_kbd_tail) {
        return;
    }
    s_kbd_queue[s_kbd_head] = key;
    s_kbd_head = next;
}

static void kbd_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    if (s_kbd_pressed) {
        data->key = s_kbd_last_key;
        data->state = LV_INDEV_STATE_RELEASED;
        s_kbd_pressed = false;
        if (s_kbd_head != s_kbd_tail) {
            data->continue_reading = true;
        }
        return;
    }

    if (s_kbd_head != s_kbd_tail) {
        uint32_t key = s_kbd_queue[s_kbd_tail];
        s_kbd_tail = (s_kbd_tail + 1) % NK_KBD_QUEUE_SIZE;
        s_kbd_last_key = key;
        s_kbd_pressed = true;
        data->key = key;
        data->state = LV_INDEV_STATE_PRESSED;
        data->continue_reading = true;
        return;
    }

    data->key = s_kbd_last_key;
    data->state = LV_INDEV_STATE_RELEASED;
}

static void ptr_push(int32_t x, int32_t y, bool pressed, bool is_motion) {
    if (s_fb_w > 0) {
        if (x < 0) {
            x = 0;
        } else if (x >= s_fb_w) {
            x = s_fb_w - 1;
        }
    }
    if (s_fb_h > 0) {
        if (y < 0) {
            y = 0;
        } else if (y >= s_fb_h) {
            y = s_fb_h - 1;
        }
    }

    if (is_motion && s_ptr_head != s_ptr_tail) {
        size_t prev = (s_ptr_head + NK_PTR_QUEUE_SIZE - 1) % NK_PTR_QUEUE_SIZE;
        if (s_ptr_queue[prev].is_motion && s_ptr_queue[prev].pressed == pressed) {
            s_ptr_queue[prev].x = x;
            s_ptr_queue[prev].y = y;
            return;
        }
    }

    size_t next = (s_ptr_head + 1) % NK_PTR_QUEUE_SIZE;
    if (next == s_ptr_tail) {
        s_ptr_tail = (s_ptr_tail + 1) % NK_PTR_QUEUE_SIZE;
    }
    s_ptr_queue[s_ptr_head].x = x;
    s_ptr_queue[s_ptr_head].y = y;
    s_ptr_queue[s_ptr_head].pressed = pressed;
    s_ptr_queue[s_ptr_head].is_motion = is_motion;
    s_ptr_head = next;
}

static void pointer_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    if (s_ptr_head != s_ptr_tail) {
        nk_ptr_event ev = s_ptr_queue[s_ptr_tail];
        s_ptr_tail = (s_ptr_tail + 1) % NK_PTR_QUEUE_SIZE;
        s_ptr_x = ev.x;
        s_ptr_y = ev.y;
        s_ptr_pressed = ev.pressed;
        data->point.x = s_ptr_x;
        data->point.y = s_ptr_y;
        data->state = s_ptr_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        data->continue_reading = (s_ptr_head != s_ptr_tail);
        return;
    }
    data->point.x = s_ptr_x;
    data->point.y = s_ptr_y;
    data->state = s_ptr_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = false;
}

static void on_text_input_toggle(bool active, void *userdata) {
    (void)userdata;
    if (s_window == NULL) {
        return;
    }
    if (active) {
        /* ユーザーが手動でキーボードを閉じた直後の再タップでも確実に再表示する */
        (void)SDL_StartTextInput(s_window);
        s_text_input_active = true;
    } else {
        if (s_text_input_active || SDL_TextInputActive(s_window)) {
            (void)SDL_StopTextInput(s_window);
        }
        s_text_input_active = false;
    }
}

/* ---------------------------------------------------------------- Android プラットフォーム連携 */

static void sync_android_permissions(void) {
    int exact_alarm = 1;
    int fsi = 1;
    int notif = 1;
    (void)nk_android_bridge_capability(0, &exact_alarm);
    (void)nk_android_bridge_capability(1, &fsi);
    (void)nk_android_bridge_capability(2, &notif);

    int mic_atomic = atomic_load(&s_mic_perm_state);
    bool mic_ok = (mic_atomic != 0);
    int notif_atomic = atomic_load(&s_notif_perm_state);
    bool notif_ok = (notif != 0) || (notif_atomic == 1);

    if (s_main_ui_ready) {
        nk_app_state_set_permissions(mic_ok, notif_ok, exact_alarm != 0, fsi != 0);
    }
    if (s_in_permissions) {
        if (mic_atomic == 1) {
            nk_ui_permissions_set_mic_status(NK_PERM_STATUS_GRANTED);
        } else if (mic_atomic == 0) {
            nk_ui_permissions_set_mic_status(NK_PERM_STATUS_DENIED);
        }
        if (notif_ok) {
            nk_ui_permissions_set_notification_status(NK_PERM_STATUS_GRANTED);
        } else if (notif_atomic == 0) {
            nk_ui_permissions_set_notification_status(NK_PERM_STATUS_DENIED);
        }
    }
}

static void SDLCALL on_notif_permission_cb(void *userdata, const char *permission, bool granted) {
    (void)userdata;
    (void)permission;
    atomic_store(&s_notif_perm_state, granted ? 1 : 0);
    atomic_store(&s_perm_update_pending, true);
    (void)nk_events_push(NK_EVENT_PERMISSION_STATE, 2, granted ? 1 : 0);
}

static void SDLCALL on_mic_permission_cb(void *userdata, const char *permission, bool granted) {
    (void)userdata;
    (void)permission;
    atomic_store(&s_mic_perm_state, granted ? 1 : 0);
    atomic_store(&s_perm_update_pending, true);
    (void)nk_events_push(NK_EVENT_PERMISSION_STATE, 1, granted ? 1 : 0);
    if (SDL_GetAndroidSDKVersion() >= 33) {
        int notif_allowed = 0;
        if (nk_android_bridge_notifications_allowed(&notif_allowed) != NK_OK || !notif_allowed) {
            (void)SDL_RequestAndroidPermission("android.permission.POST_NOTIFICATIONS",
                                               on_notif_permission_cb, NULL);
        }
    }
}

static void android_request_mic_permission(void *userdata) {
    (void)userdata;
    (void)SDL_RequestAndroidPermission("android.permission.RECORD_AUDIO", on_mic_permission_cb,
                                       NULL);
}

static void android_request_notif_permission(void *userdata) {
    (void)userdata;
    if (SDL_GetAndroidSDKVersion() >= 33) {
        (void)SDL_RequestAndroidPermission("android.permission.POST_NOTIFICATIONS",
                                           on_notif_permission_cb, NULL);
    } else {
        (void)nk_android_bridge_open_settings(3);
    }
}

static void android_open_system_settings(const char *page_name, void *userdata) {
    (void)userdata;
    int page = 0; /* PAGE_APP_DETAILS */
    if (page_name != NULL) {
        if (strcmp(page_name, "exact_alarm") == 0) {
            page = 1;
        } else if (strcmp(page_name, "fsi") == 0) {
            page = 2;
        } else if (strcmp(page_name, "notifications") == 0) {
            page = 3;
        } else if (strcmp(page_name, "battery_optimization") == 0) {
            page = 4;
        }
    }
    (void)nk_android_bridge_open_settings(page);
}

static bool android_start_tracking(void *userdata) {
    (void)userdata;
    if (s_database == NULL) {
        return false;
    }
    nk_result rc = nk_android_night_ui_start_recording(s_database);
    (void)__android_log_print(rc == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, NK_LOG_TAG,
                              "UI requested recording start: result=%d", (int)rc);
    return rc == NK_OK;
}

static void android_stop_tracking(void *userdata) {
    (void)userdata;
    nk_result rc = nk_android_bridge_night_stop();
    (void)__android_log_print(rc == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, NK_LOG_TAG,
                              "UI requested recording stop: result=%d", (int)rc);
}

static void android_retry_analysis(void *userdata) {
    (void)userdata;
    nk_result rc = nk_android_night_ui_retry_analysis();
    if (rc == NK_OK) {
        nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_ANALYZING);
    } else {
        nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_FAILED);
    }
}

static void request_onboarding_permissions(void) {
    android_request_mic_permission(NULL);
}

/* ---------------------------------------------------------------- オンボーディング遷移 */

static void enter_main_ui_now(void) {
    s_in_permissions = false;
    lv_obj_t *main_scr = lv_obj_create(NULL);
    lv_screen_load(main_scr);
    nk_ui_permissions_destroy();
    nk_ui_agreement_destroy();
    nk_ui_init();
    s_main_ui_ready = true;

    if (s_startup_recovery.has_interruption) {
        nk_app_state_apply_interruption_times(s_startup_recovery.interrupted_session_id,
                                              s_startup_recovery.gap_start_ms,
                                              s_startup_recovery.gap_end_ms);
    }
    nk_app_state_refresh_battery();
    sync_android_permissions();
    nk_ui_refresh();
    s_dirty = true;
}

static void switch_to_main_ui_async(void *unused) {
    (void)unused;
    enter_main_ui_now();
}

static void goto_main_ui(void) {
    (void)lv_async_call(switch_to_main_ui_async, NULL);
}

static void switch_to_permissions_async(void *unused) {
    (void)unused;
    nk_ui_agreement_destroy();
    s_in_permissions = true;
    nk_ui_permissions_create(goto_main_ui, request_onboarding_permissions);
    sync_android_permissions();
    s_dirty = true;
}

static void goto_permissions(void) {
    (void)lv_async_call(switch_to_permissions_async, NULL);
}

/* ---------------------------------------------------------------- 描画・高DPI・セーフエリア */

static uint32_t lv_tick_cb(void) {
    return (uint32_t)SDL_GetTicks();
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    if (s_texture != NULL) {
        int32_t w = lv_area_get_width(area);
        int32_t h = lv_area_get_height(area);
        SDL_Rect rect = {area->x1, area->y1, w, h};
        (void)SDL_UpdateTexture(s_texture, &rect, px_map, w * 4);
    }
    if (lv_display_flush_is_last(disp)) {
        s_dirty = true;
    }
    lv_display_flush_ready(disp);
}

static void apply_window_safe_area(void) {
    if (s_window == NULL || s_fb_w <= 0 || s_fb_h <= 0) {
        return;
    }
    int win_w = 0;
    int win_h = 0;
    if (!SDL_GetWindowSize(s_window, &win_w, &win_h) || win_w <= 0 || win_h <= 0) {
        return;
    }
    SDL_Rect safe = {0, 0, win_w, win_h};
    if (!SDL_GetWindowSafeArea(s_window, &safe)) {
        return;
    }

    float sx = (float)s_fb_w / (float)win_w;
    float sy = (float)s_fb_h / (float)win_h;
    int32_t top_px = (int32_t)((float)safe.y * sy + 0.5f);
    int32_t left_px = (int32_t)((float)safe.x * sx + 0.5f);
    int32_t right_px = (int32_t)((float)(win_w - (safe.x + safe.w)) * sx + 0.5f);
    int32_t bottom_px = (int32_t)((float)(win_h - (safe.y + safe.h)) * sy + 0.5f);

    /*
     * Android の SDL_GetWindowSafeArea() は左右端の戻るジェスチャ領域（systemGestures）も
     * 差し引く。縦画面では左右ノッチはなく、カード幅圧迫や下部タブ左右の隙間を生むため、
     * 縦向き時は上下（ステータスバー・カットアウト・ナビゲーションバー）のみ適用する。
     */
    int32_t apply_left = (s_fb_h > s_fb_w) ? 0 : left_px;
    int32_t apply_right = (s_fb_h > s_fb_w) ? 0 : right_px;

    (void)__android_log_print(
        ANDROID_LOG_INFO, NK_LOG_TAG,
        "SafeArea px: raw=(t=%d b=%d l=%d r=%d) applied=(t=%d b=%d l=%d r=%d) fb=%dx%d",
        (int)top_px, (int)bottom_px, (int)left_px, (int)right_px, (int)top_px, (int)bottom_px,
        (int)apply_left, (int)apply_right, s_fb_w, s_fb_h);
    nk_ui_set_safe_insets(top_px, bottom_px, apply_left, apply_right);
}

static bool configure_display_surface(int req_w, int req_h) {
    if (req_w <= 0 || req_h <= 0) {
        req_w = NK_DEFAULT_FB_W;
        req_h = NK_DEFAULT_FB_H;
    }
    if (s_disp != NULL && s_texture != NULL && req_w == s_fb_w && req_h == s_fb_h) {
        return true;
    }

    size_t buf_pixels = (size_t)req_w * (size_t)NK_PARTIAL_BUF_LINES;
    size_t buf_bytes = buf_pixels * sizeof(uint32_t);
    uint32_t *new_buf = (uint32_t *)SDL_malloc(buf_bytes);
    if (new_buf == NULL) {
        return false;
    }

    SDL_Texture *new_tex = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_XRGB8888,
                                             SDL_TEXTUREACCESS_STREAMING, req_w, req_h);
    if (new_tex == NULL) {
        SDL_free(new_buf);
        return false;
    }
    (void)SDL_SetTextureScaleMode(new_tex, SDL_SCALEMODE_NEAREST);

    if (s_texture != NULL) {
        SDL_DestroyTexture(s_texture);
    }
    s_texture = new_tex;

    s_fb_w = req_w;
    s_fb_h = req_h;

    float ui_scale = (float)req_w / NK_LOGICAL_BASE_W;
    if (ui_scale < 1.0f) {
        ui_scale = 1.0f;
    }
    nk_theme_set_ui_scale(ui_scale);

    if (s_disp == NULL) {
        s_disp = lv_display_create(req_w, req_h);
        lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_XRGB8888);
        lv_display_set_flush_cb(s_disp, flush_cb);
    } else {
        lv_display_set_resolution(s_disp, req_w, req_h);
    }
    lv_display_set_dpi(s_disp, (int32_t)(160.0f * ui_scale + 0.5f));
    lv_display_set_buffers(s_disp, new_buf, NULL, (uint32_t)buf_bytes,
                           LV_DISPLAY_RENDER_MODE_PARTIAL);

    if (s_draw_buf != NULL) {
        SDL_free(s_draw_buf);
    }
    s_draw_buf = new_buf;

    if (s_pointer_indev != NULL) {
        int32_t lim = nk_px(10);
        if (lim > 64) {
            lim = 64;
        }
        lv_indev_set_scroll_limit(s_pointer_indev, (uint8_t)lim);
        lv_indev_set_scroll_throw(s_pointer_indev, 10);
    }

    (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG,
                              "Display configured: %dx%d (ui_scale=%.2f)", s_fb_w, s_fb_h,
                              (double)ui_scale);
    apply_window_safe_area();
    s_dirty = true;
    return true;
}

static void present_frame(void) {
    if (s_renderer == NULL || s_texture == NULL) {
        return;
    }
    (void)SDL_SetRenderDrawColor(s_renderer, 14, 19, 48, 255);
    (void)SDL_RenderClear(s_renderer);
    (void)SDL_RenderTexture(s_renderer, s_texture, NULL, NULL);
    (void)SDL_RenderPresent(s_renderer);
}

static void sync_analysis_flow_to_ui(void) {
    nk_app_job_status st;
    if (nk_android_night_ui_analysis_status(&st) != NK_OK) {
        return;
    }
    if (st.state == s_last_synced_job_state) {
        return;
    }
    s_last_synced_job_state = st.state;
    if (!s_main_ui_ready) {
        return;
    }
    if (st.state == NK_APP_JOB_RUNNING) {
        nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_ANALYZING);
    } else if (st.state == NK_APP_JOB_FAILED) {
        nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_FAILED);
    } else if (st.state == NK_APP_JOB_SUCCEEDED) {
        nk_ui_reload_store();
        nk_app_state_set_analysis_state(NK_ANALYSIS_RUN_OK);
        nk_ui_refresh();
    }
}

/* ---------------------------------------------------------------- SDL イベント処理 */

static void handle_text_input_event(const char *text) {
    if (text == NULL || text[0] == '\0') {
        return;
    }
    lv_obj_t *focused = s_default_group != NULL ? lv_group_get_focused(s_default_group) : NULL;
    if (focused != NULL && lv_obj_check_type(focused, &lv_textarea_class)) {
        lv_textarea_add_text(focused, text);
        return;
    }
    const unsigned char *p = (const unsigned char *)text;
    while (*p != '\0') {
        if (*p >= 0x20U && *p <= 0x7EU) {
            kbd_push((uint32_t)(*p));
        }
        p++;
    }
}

static void handle_key_down(const SDL_KeyboardEvent *kev, bool *running) {
    if (kev->scancode == SDL_SCANCODE_AC_BACK || kev->key == SDLK_ESCAPE) {
        if (s_text_input_active && s_window != NULL && SDL_TextInputActive(s_window)) {
            nk_ui_notify_text_input(false);
            return;
        }
        s_text_input_active = false;
        if (s_main_ui_ready) {
            if (nk_ui_back()) {
                return;
            }
            if (nk_ui_current() == NK_UI_TRACKING) {
                /* UX-2 4章：計測中は戻るボタンでアプリを終了しない */
                return;
            }
        }
        *running = false;
        return;
    }

    switch (kev->key) {
    case SDLK_BACKSPACE:
        kbd_push(LV_KEY_BACKSPACE);
        break;
    case SDLK_DELETE:
        kbd_push(LV_KEY_DEL);
        break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        nk_ui_notify_text_input(false);
        kbd_push(LV_KEY_ENTER);
        break;
    case SDLK_LEFT:
        kbd_push(LV_KEY_LEFT);
        break;
    case SDLK_RIGHT:
        kbd_push(LV_KEY_RIGHT);
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- エントリポイント */

int main(int argc, char *argv[]) {
    char cipher_version[96];
    nk_result database_result = NK_ERROR_IO;
    int has_consent = 0;
    int exit_code = 0;
    bool running = true;
    bool drawing_enabled = true;

    if (!read_cipher_version(cipher_version, sizeof(cipher_version))) {
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "SQLCipher version check failed");
        return 1;
    }
    (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG, "%s", cipher_version);

    (void)SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait");
    (void)SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    /* Android ではタッチを FINGER イベントで直接扱うため、補助ヒントを明示的に無効化する */
    (void)SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");

    nk_android_night_ui_init();

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    if (argc == 2 && strcmp(argv[1], "--tm02-report-only") == 0) {
        int report_result = show_saved_report();
        SDL_Quit();
        return report_result;
    }

    (void)nk_events_init();

    database_result = open_application_database(&s_database, &has_consent);
    if (database_result == NK_OK) {
        (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG,
                                  "Encrypted DB ready; measurement consent=%d", has_consent);
    } else {
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG,
                                  "Database initialization failed: %d", (int)database_result);
        if (s_database != NULL) {
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Database detail: %s",
                                      nk_data_last_error(s_database));
        }
    }

    if (!SDL_CreateWindowAndRenderer("ねむのき", 0, 0, SDL_WINDOW_RESIZABLE, &s_window,
                                     &s_renderer)) {
        SDL_Log("Window creation failed: %s", SDL_GetError());
        exit_code = 1;
        goto cleanup;
    }
    (void)SDL_SetRenderVSync(s_renderer, 1);

    /* 起動直後にソフトウェアキーボードが開かないよう明示的に停止しておく */
    (void)SDL_StopTextInput(s_window);

    int init_w = 0;
    int init_h = 0;
    (void)SDL_GetWindowSizeInPixels(s_window, &init_w, &init_h);

    lv_init();
    lv_tick_set_cb(lv_tick_cb);

    if (!configure_display_surface(init_w, init_h)) {
        SDL_Log("LVGL display setup failed");
        exit_code = 1;
        goto cleanup;
    }

    s_font_data = SDL_LoadFile("fonts/NotoSansJP-Regular.ttf", &s_font_size);
    if (s_font_data == NULL || s_font_size == 0) {
        (void)__android_log_print(ANDROID_LOG_WARN, NK_LOG_TAG,
                                  "Failed to load NotoSansJP-Regular.ttf from assets: %s",
                                  SDL_GetError());
    } else {
        (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG,
                                  "Loaded NotoSansJP-Regular.ttf (%zu bytes)", s_font_size);
        (void)nk_ui_font_init_memory(s_disp, s_font_data, s_font_size, 16);
    }
    nk_theme_init(s_font_data, s_font_size, NULL, 0);

    s_default_group = lv_group_create();
    lv_group_set_default(s_default_group);

    s_pointer_indev = lv_indev_create();
    lv_indev_set_type(s_pointer_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_pointer_indev, pointer_read_cb);
    lv_indev_set_display(s_pointer_indev, s_disp);
    {
        int32_t lim = nk_px(10);
        if (lim > 64) {
            lim = 64;
        }
        lv_indev_set_scroll_limit(s_pointer_indev, (uint8_t)lim);
        lv_indev_set_scroll_throw(s_pointer_indev, 10);
    }

    s_kbd_indev = lv_indev_create();
    lv_indev_set_type(s_kbd_indev, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(s_kbd_indev, kbd_read_cb);
    lv_indev_set_display(s_kbd_indev, s_disp);
    lv_indev_set_group(s_kbd_indev, s_default_group);

    nk_ui_set_text_input_handler(on_text_input_toggle, NULL);

    if (database_result == NK_OK) {
        nk_android_bridge_init_automode();
        nk_result analysis_init = nk_android_night_ui_analysis_init();
        if (analysis_init != NK_OK) {
            (void)__android_log_print(ANDROID_LOG_WARN, NK_LOG_TAG,
                                      "Analysis initialization returned: %d", (int)analysis_init);
        }
    }

    nk_app_platform_ops android_ops = {0};
    android_ops.request_mic_permission = android_request_mic_permission;
    android_ops.request_notif_permission = android_request_notif_permission;
    android_ops.open_system_settings = android_open_system_settings;
    android_ops.start_tracking = android_start_tracking;
    android_ops.stop_tracking = android_stop_tracking;
    android_ops.retry_analysis = android_retry_analysis;
    nk_app_state_set_platform_ops(&android_ops);

    if (database_result == NK_OK &&
        nk_data_consent_needs_reagreement(NK_DATA_CONSENT_CURRENT_VERSION)) {
        bool is_reagree = nk_data_consent_is_agreed();
        nk_ui_agreement_create(goto_permissions, is_reagree);
    } else {
        enter_main_ui_now();
    }

    while (running) {
        if (database_result == NK_OK) {
            (void)nk_android_night_ui_update();
            sync_analysis_flow_to_ui();
        }

        if (atomic_exchange(&s_perm_update_pending, false)) {
            sync_android_permissions();
            if (s_main_ui_ready) {
                nk_ui_refresh();
            }
            s_dirty = true;
        }

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (s_main_ui_ready && nk_ui_handle_sdl_event(&event)) {
                s_dirty = true;
                continue;
            }
            switch (event.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_WILL_ENTER_BACKGROUND:
            case SDL_EVENT_DID_ENTER_BACKGROUND:
                drawing_enabled = false;
                if (s_touch_active || s_ptr_pressed) {
                    s_touch_active = false;
                    ptr_push(s_ptr_x, s_ptr_y, false, false);
                }
                nk_ui_notify_text_input(false);
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                drawing_enabled = true;
                apply_window_safe_area();
                if (s_main_ui_ready) {
                    nk_app_state_refresh_battery();
                    sync_android_permissions();
                    nk_ui_refresh();
                }
                if (lv_screen_active() != NULL) {
                    lv_obj_invalidate(lv_screen_active());
                }
                s_dirty = true;
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_RESIZED: {
                int new_w = 0;
                int new_h = 0;
                if (SDL_GetWindowSizeInPixels(s_window, &new_w, &new_h) && new_w > 0 && new_h > 0 &&
                    (new_w != s_fb_w || new_h != s_fb_h)) {
                    if (configure_display_surface(new_w, new_h) && s_main_ui_ready) {
                        nk_ui_refresh();
                    }
                } else {
                    apply_window_safe_area();
                }
                if (lv_screen_active() != NULL) {
                    lv_obj_invalidate(lv_screen_active());
                }
                s_dirty = true;
                break;
            }
            case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
                apply_window_safe_area();
                if (s_main_ui_ready) {
                    nk_ui_refresh();
                }
                if (lv_screen_active() != NULL) {
                    lv_obj_invalidate(lv_screen_active());
                }
                s_dirty = true;
                break;
            case SDL_EVENT_WINDOW_EXPOSED:
            case SDL_EVENT_RENDER_TARGETS_RESET:
            case SDL_EVENT_RENDER_DEVICE_RESET:
                if (lv_screen_active() != NULL) {
                    lv_obj_invalidate(lv_screen_active());
                }
                s_dirty = true;
                break;
            case SDL_EVENT_FINGER_DOWN:
                if (!s_touch_active) {
                    s_touch_active = true;
                    s_active_finger = event.tfinger.fingerID;
                    int32_t fx = (int32_t)(event.tfinger.x * (float)s_fb_w + 0.5f);
                    int32_t fy = (int32_t)(event.tfinger.y * (float)s_fb_h + 0.5f);
                    ptr_push(fx, fy, true, false);
                }
                break;
            case SDL_EVENT_FINGER_MOTION:
                if (s_touch_active && event.tfinger.fingerID == s_active_finger) {
                    int32_t fx = (int32_t)(event.tfinger.x * (float)s_fb_w + 0.5f);
                    int32_t fy = (int32_t)(event.tfinger.y * (float)s_fb_h + 0.5f);
                    ptr_push(fx, fy, true, true);
                }
                break;
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                if (s_touch_active && event.tfinger.fingerID == s_active_finger) {
                    int32_t fx = (int32_t)(event.tfinger.x * (float)s_fb_w + 0.5f);
                    int32_t fy = (int32_t)(event.tfinger.y * (float)s_fb_h + 0.5f);
                    ptr_push(fx, fy, false, false);
                    s_touch_active = false;
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (!s_touch_active) {
                    int win_w = 0;
                    int win_h = 0;
                    if (SDL_GetWindowSize(s_window, &win_w, &win_h) && win_w > 0 && win_h > 0) {
                        int32_t mx =
                            (int32_t)(event.motion.x * (float)s_fb_w / (float)win_w + 0.5f);
                        int32_t my =
                            (int32_t)(event.motion.y * (float)s_fb_h / (float)win_h + 0.5f);
                        ptr_push(mx, my, s_ptr_pressed, true);
                    }
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (!s_touch_active && event.button.button == SDL_BUTTON_LEFT) {
                    int win_w = 0;
                    int win_h = 0;
                    if (SDL_GetWindowSize(s_window, &win_w, &win_h) && win_w > 0 && win_h > 0) {
                        int32_t mx =
                            (int32_t)(event.button.x * (float)s_fb_w / (float)win_w + 0.5f);
                        int32_t my =
                            (int32_t)(event.button.y * (float)s_fb_h / (float)win_h + 0.5f);
                        ptr_push(mx, my, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN, false);
                    }
                }
                break;
            case SDL_EVENT_TEXT_INPUT:
                handle_text_input_event(event.text.text);
                break;
            case SDL_EVENT_KEY_DOWN:
                handle_key_down(&event.key, &running);
                break;
            default:
                break;
            }
        }

        if (!running) {
            break;
        }
        if (!drawing_enabled) {
            SDL_Delay(100);
            continue;
        }

        if (s_pointer_indev != NULL && s_ptr_head != s_ptr_tail) {
            lv_indev_read(s_pointer_indev);
        }
        if (s_kbd_indev != NULL && (s_kbd_head != s_kbd_tail || s_kbd_pressed)) {
            lv_indev_read(s_kbd_indev);
        }

        uint32_t wait_ms = lv_timer_handler();
        if (s_dirty) {
            s_dirty = false;
            present_frame();
        }
        if (wait_ms > 16U) {
            wait_ms = 16U;
        }
        SDL_Delay(wait_ms > 0U ? wait_ms : 1U);
    }

cleanup:
    nk_ui_set_text_input_handler(NULL, NULL);
    nk_app_state_set_platform_ops(NULL);
    if (s_window != NULL) {
        (void)SDL_StopTextInput(s_window);
    }
    nk_ui_agreement_destroy();
    nk_ui_permissions_destroy();
    nk_ui_privacy_destroy();
    if (s_main_ui_ready) {
        nk_ui_deinit();
        s_main_ui_ready = false;
    }
    nk_theme_deinit();
    nk_ui_font_deinit();
    if (s_disp != NULL) {
        lv_display_delete(s_disp);
        s_disp = NULL;
    }
    if (s_default_group != NULL) {
        lv_group_delete(s_default_group);
        s_default_group = NULL;
    }
    lv_deinit();

    if (s_draw_buf != NULL) {
        SDL_free(s_draw_buf);
        s_draw_buf = NULL;
    }
    if (s_font_data != NULL) {
        SDL_free(s_font_data);
        s_font_data = NULL;
        s_font_size = 0;
    }
    if (nk_android_night_ui_shutdown() != NK_OK) {
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Night service shutdown failed");
        exit_code = 1;
    }
    if (s_texture != NULL) {
        SDL_DestroyTexture(s_texture);
        s_texture = NULL;
    }
    if (s_renderer != NULL) {
        SDL_DestroyRenderer(s_renderer);
        s_renderer = NULL;
    }
    if (s_window != NULL) {
        SDL_DestroyWindow(s_window);
        s_window = NULL;
    }
    nk_automode_deinit();
    nk_curtain_deinit();
    nk_db_close(); /* Unbind the borrowed UI connection before closing it. */
    if (s_database != NULL) {
        nk_result close_result = nk_data_close(s_database);
        s_database = NULL;
        if (close_result != NK_OK) {
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Database close failed: %d",
                                      (int)close_result);
            exit_code = 1;
        }
    }
    SDL_Quit();
    return exit_code;
}

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnLaunch(
    JNIEnv *env, jclass bridge_class, jint reason, jint id) {
    (void)env;
    (void)bridge_class;
    (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG, "Application launched: reason=%d id=%d",
                              (int)reason, (int)id);
}

/* END NK_ANDROID_MAIN_C */
